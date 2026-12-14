// Soft-off policy: on USB or on battery, the automatic off after a stretch
// with nothing to do, the critical battery cut-off and the battery time left.
// The display task feeds it battery reads and activity and acts on the
// answers; nothing here touches hardware.
//
// Pure C with no ESP-IDF dependencies (host tested in test/host/power).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Average battery current (positive while charging) below this means the
// board runs from its battery. Without esp_pm the board draws 25 mA or more
// on battery, so the margin is wide; re-tune it if light sleep is added.
#define PWR_ON_BATTERY_MA (-10)

// Critical battery voltage, regardless of the gauge's percentage.
#define PWR_CRITICAL_MV 3400
// During a firmware update the battery cut-off waits for the update to end,
// down to this voltage.
#define PWR_UPDATE_FLOOR_MV 3300

// The automatic-off warning shows this long before the board turns off.
#define PWR_AUTO_OFF_WARN_MS 60000u

// Time left needs this much on-battery current history first.
#define PWR_DRAIN_MIN_MS (2u * 60u * 1000u)

// --- Power button around deep sleep ---

// The button counts as released after reading released for this long.
#define PWR_RELEASE_MS 40
// After a wake from soft-off, a hold this long is a stuck button.
#define PWR_STUCK_AT_WAKE_MS 8000u
// A running hold this long is a stuck button.
#define PWR_STUCK_HOLD_MS 15000u

typedef struct {
    bool up;            // the last read was released
    uint32_t up_since_ms;
} pwr_release_t;

void pwr_release_init(pwr_release_t *r);

// Feeds one read of the button (held = pressed) at now_ms. True once it has
// read released for PWR_RELEASE_MS in a row, so contact bounce on release
// does not count as a new press.
bool pwr_release_poll(pwr_release_t *r, bool held, uint32_t now_ms);

typedef enum {
    PWR_WAKE_WAIT,   // keep polling
    PWR_WAKE_SLEEP,  // let go before the on-hold time: back to sleep
    PWR_WAKE_BOOT,   // held for the on-hold time: start
} pwr_wake_t;

// One poll of the power button after a wake from soft-off. since_wake_ms is
// the time since the wake, on_hold_ms CONFIG_NS_POWER_ON_HOLD_MS.
pwr_wake_t pwr_wake_poll(pwr_release_t *r, bool held, uint32_t since_wake_ms, uint32_t on_hold_ms);

// --- On USB or on battery ---

// The last two signed battery current reads.
typedef struct {
    int ma[2];
    uint8_t count;  // reads so far, at most 2
} pwr_source_t;

void pwr_source_init(pwr_source_t *s);

// Adds one battery current read (board_battery_t.current_ma). Feed each new
// gauge read once: board_battery_read caches for 2 s.
void pwr_source_add(pwr_source_t *s, int current_ma);

// True when the board runs from external power (USB): no battery, no reads
// yet, or the average of the last two reads is not below PWR_ON_BATTERY_MA.
// "No reads yet" counts as external so the automatic off and the critical
// cut-off never act on missing data.
bool pwr_on_external_power(const pwr_source_t *s, bool has_battery);

// --- Automatic off ---

typedef enum {
    PWR_AUTO_OFF_NONE,  // nothing to show
    PWR_AUTO_OFF_WARN,  // show the countdown (left_ms)
    PWR_AUTO_OFF_NOW,   // turn off now (reason "not in use")
} pwr_auto_off_t;

// Anything that keeps the board on. The board counts as idle on battery with
// no survey, no pairing window, no update and no records held for a phone (or
// held longer than the hold limit). A connected phone alone does not keep it
// on: an app left in the background holds the link but sends nothing. The
// idle time restarts when a phone sends a command, when a connection ends and
// on a button press, so the board turns off the timeout after the last of
// those.
typedef struct {
    bool on_external_power;
    bool connected;  // any BLE connection, idle or not
    // link_mono_ms() of the phone's last command other than AckRecords (a
    // Hello on every connection counts), 0 if none since boot.
    uint64_t phone_used_ms;
    bool surveying;
    bool pairing_window;
    bool ota;
    // A survey stopped and records the phone has not acknowledged are still
    // stored (link_records_held): the board stays on
    // and advertising so the phone can collect them (protocol.md section 5).
    bool holding_records;
} pwr_activity_t;

typedef struct {
    uint64_t idle_since_ms;
    bool started;
    bool connected;          // connected was true on the last tick
    bool holding;            // holding_records was true on the last tick
    uint64_t hold_since_ms;  // when it became true
} pwr_auto_off_state_t;

void pwr_auto_off_init(pwr_auto_off_state_t *a, uint64_t now_ms);

// A button press: restarts the idle time (it also cancels a warning). It
// does not restart the hold time.
void pwr_auto_off_reset(pwr_auto_off_state_t *a, uint64_t now_ms);

// Called often (every display tick). timeout_ms is CONFIG_NS_AUTO_OFF_MIN in
// ms, 0 disables the automatic off. hold_ms is CONFIG_NS_AUTO_OFF_HOLD_MIN in
// ms: held records keep the board on for at most that long from when the
// hold began (0: they do not), and the idle time counts from the end of the
// hold. The critical battery cut-off does not wait for held records. left_ms
// (may be NULL) receives the time until the board turns off, 0 when there is
// no countdown. The warning starts PWR_AUTO_OFF_WARN_MS before the end.
pwr_auto_off_t pwr_auto_off_tick(pwr_auto_off_state_t *a, const pwr_activity_t *act, uint64_t now_ms,
                                 uint32_t timeout_ms, uint32_t hold_ms, uint32_t *left_ms);

// --- Critical battery ---

typedef struct {
    uint8_t low_reads;  // critical reads in a row
} pwr_critical_t;

void pwr_critical_init(pwr_critical_t *c);

// Adds one new battery read. Critical means on battery and the charge at or
// below critical_percent (CONFIG_NS_POWER_CRITICAL_PERCENT; percent < 0 is
// unknown) or the voltage below PWR_CRITICAL_MV (mv 0 is unknown). Returns
// true from the second critical read in a row: flush and turn off with the
// reason "battery". A read that is not critical starts the count again.
bool pwr_critical_add(pwr_critical_t *c, bool on_external_power, int percent, uint32_t mv, int critical_percent);

// Whether a critical battery turn-off waits because a firmware update is
// writing flash: turning off mid-update throws the update away. It waits
// unless the voltage (mv 0 is unknown) is below PWR_UPDATE_FLOOR_MV. The
// update ends either way (done, failed, or 5 minutes idle), and the cut-off
// then goes ahead on the next read.
bool pwr_critical_waits_for_update(bool updating, uint32_t mv);

// --- Battery time left ---

#define PWR_DRAIN_BUCKETS 10
#define PWR_DRAIN_BUCKET_MS 30000u  // 10 x 30 s: a 5 minute average

// Battery current history while on battery, in 30 s buckets. Reads come every
// 2 s with the screen lit and every 30 s while it is dark; each bucket's mean
// weighs the same, so the average is over time rather than over reads.
typedef struct {
    int32_t sum_ma[PWR_DRAIN_BUCKETS];
    uint16_t reads[PWR_DRAIN_BUCKETS];
    uint32_t slot[PWR_DRAIN_BUCKETS];  // now_ms / PWR_DRAIN_BUCKET_MS of the bucket
    uint64_t since_ms;                 // first read of the current on-battery run
    bool running;
} pwr_drain_t;

void pwr_drain_init(pwr_drain_t *d);

// Adds one battery current read. A read on external power clears the history:
// charging currents say nothing about the drain.
void pwr_drain_add(pwr_drain_t *d, uint64_t now_ms, int current_ma, bool on_external_power);

// Average drain over the last 5 minutes, in mA (positive). False until there
// are PWR_DRAIN_MIN_MS of on-battery history, or when the average is not a
// drain.
bool pwr_drain_avg_ma(const pwr_drain_t *d, uint64_t now_ms, int *drain_ma);

// Minutes left: percent / 100 x capacity_mah / drain_ma, rounded to 10 min
// steps below 1 h (at least 10) and to whole hours from 1 h. 0 when unknown
// (percent < 0, no capacity or no drain).
uint32_t pwr_time_left_min(int percent, uint32_t capacity_mah, int drain_ma);

#ifdef __cplusplus
}
#endif
