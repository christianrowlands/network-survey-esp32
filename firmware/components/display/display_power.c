// The screen task's side of the power policy (power_policy.h): feeds it the
// battery reads, and asks it whether the board runs from USB, how long the
// battery lasts, and whether to turn off on its own (no phone, critical
// battery, a stuck power button). Optionally logs the average battery
// current for power measurements. Screen task only.

#include <stdlib.h>

#include "display_internal.h"
#include "esp_log.h"
#include "link.h"
#include "power.h"
#include "power_policy.h"
#include "sdkconfig.h"
#include "ui_io.h"

static const char *TAG = "power";

#define LOG_EVERY_MS 60000u

_Static_assert((int)DM_OFF_NONE == (int)POWER_REASON_NONE && (int)DM_OFF_MANUAL == (int)POWER_REASON_MANUAL &&
                   (int)DM_OFF_NO_PHONE == (int)POWER_REASON_NO_PHONE &&
                   (int)DM_OFF_BATTERY == (int)POWER_REASON_BATTERY && (int)DM_OFF_STUCK == (int)POWER_REASON_STUCK,
               "dm_off_reason_t mirrors power_reason_t");

static pwr_source_t s_source;
static pwr_drain_t s_drain;
#if CONFIG_NS_POWER_OFF
static pwr_critical_t s_critical;
static pwr_auto_off_state_t s_auto_off;
static bool s_critical_waiting;  // logged once that the cut-off waits for an update
#endif

// 60 s current log (CONFIG_NS_DISPLAY_LOG_CURRENT).
static int64_t s_log_sum_ma;
static uint32_t s_log_reads;
static uint64_t s_log_start_ms;

void display_power_init(uint64_t now_ms)
{
    pwr_source_init(&s_source);
    pwr_drain_init(&s_drain);
#if CONFIG_NS_POWER_OFF
    pwr_critical_init(&s_critical);
    pwr_auto_off_init(&s_auto_off, now_ms);
#endif
    s_log_start_ms = now_ms;
}

void display_power_button(uint64_t now_ms)
{
#if CONFIG_NS_POWER_OFF
    pwr_auto_off_reset(&s_auto_off, now_ms);
#else
    (void)now_ms;
#endif
}

dm_off_reason_t display_power_update(dm_input_t *in, bool fresh, uint64_t now_ms)
{
    dm_off_reason_t off = DM_OFF_NONE;
    in->last_off_reason = (dm_off_reason_t)power_last_off_reason();
    in->power_on_held = ui_io_next_power_on_hold();

    // One feed per gauge read: display_sample reads every 2 s lit, 30 s dark.
    if (fresh) {
        pwr_source_add(&s_source, in->battery_ma);
    }
    bool external = pwr_on_external_power(&s_source, in->has_battery);
    in->on_external_power = external;
    // A firmware update writes flash: the automatic turn-offs wait for it to
    // end (the manual hold shows "Can't turn off during an update").
    bool updating = in->state == DM_STATE_OTA;
    if (fresh) {
        pwr_drain_add(&s_drain, now_ms, in->battery_ma, external);
        s_log_sum_ma += in->battery_ma;
        s_log_reads++;
#if CONFIG_NS_POWER_OFF
        if (pwr_critical_add(&s_critical, external, in->battery_percent, in->battery_mv,
                             CONFIG_NS_POWER_CRITICAL_PERCENT)) {
            if (!pwr_critical_waits_for_update(updating, in->battery_mv)) {
                off = DM_OFF_BATTERY;
            } else if (!s_critical_waiting) {
                s_critical_waiting = true;
                ESP_LOGW(TAG, "battery critical: turning off after the update");
            }
        }
#endif
    }

    // The 5 minute average replaces the instant read once there is enough
    // history: the instant one jumps with every radio burst.
    int drain_ma;
    if (!external && in->battery_ma_known && pwr_drain_avg_ma(&s_drain, now_ms, &drain_ma)) {
        in->battery_ma = -drain_ma;
        uint32_t left = pwr_time_left_min(in->battery_percent, CONFIG_NS_BOARD_BATTERY_MAH, drain_ma);
        in->time_left_min = left > 0 ? (int32_t)left : -1;
    }

#if CONFIG_NS_POWER_OFF
    pwr_activity_t act = {
        .on_external_power = external,
        .connected = in->connections > 0,
        .phone_used_ms = link_last_command_ms(),
        .surveying = in->state == DM_STATE_SURVEYING,
        .pairing_window = in->window_left_ms > 0,
        .ota = in->state == DM_STATE_OTA,
        .holding_records = link_records_held(),
    };
    uint32_t left_ms = 0;
    pwr_auto_off_t a = pwr_auto_off_tick(&s_auto_off, &act, now_ms, CONFIG_NS_AUTO_OFF_MIN * 60000u,
                                         CONFIG_NS_AUTO_OFF_HOLD_MIN * 60000u, &left_ms);
    in->auto_off_left_ms = a == PWR_AUTO_OFF_WARN ? left_ms : 0;
    if (a == PWR_AUTO_OFF_NOW && off == DM_OFF_NONE) {
        off = DM_OFF_NO_PHONE;
    }
#endif
    if (power_on_hold_stuck() && !updating) {
        off = DM_OFF_STUCK;
    }
    return off;
}

void display_power_log(const dm_input_t *in, const char *screen, uint64_t now_ms)
{
#if CONFIG_NS_DISPLAY_LOG_CURRENT
    if (now_ms < s_log_start_ms + LOG_EVERY_MS) {
        return;
    }
    static const char *const STATE[] = {"idle", "surveying", "updating"};
    if (s_log_reads > 0) {
        ESP_LOGI(TAG, "current %d mA (%u reads in %u s), screen %s, backlight %u, %s, %s, battery %d%%",
                 (int)(s_log_sum_ma / (int64_t)s_log_reads), (unsigned)s_log_reads,
                 (unsigned)((now_ms - s_log_start_ms) / 1000), screen, (unsigned)display_lcd_backlight_step(),
                 STATE[in->state], in->on_external_power ? "external power" : "battery", in->battery_percent);
    } else {
        ESP_LOGI(TAG, "current: no battery reads in the last minute");
    }
    s_log_sum_ma = 0;
    s_log_reads = 0;
    s_log_start_ms = now_ms;
#else
    (void)in;
    (void)screen;
    (void)now_ms;
    (void)TAG;
#endif
}
