// Host tests for the soft-off policy (power_policy.h): on USB or on battery,
// the automatic off, the critical battery cut-off, the time left, and the
// power button checks around deep sleep.

#include <stdio.h>
#include <string.h>

#include "power_policy.h"

static int s_failures;
static int s_checks;

#define CHECK(cond)                                                                  \
    do {                                                                             \
        s_checks++;                                                                  \
        if (!(cond)) {                                                               \
            s_failures++;                                                            \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                            \
    } while (0)

#define CHECK_EQ(a, b) CHECK((long long)(a) == (long long)(b))

#define MIN_MS (60u * 1000u)

static void test_source(void)
{
    pwr_source_t s;
    pwr_source_init(&s);
    // No reads yet, or no battery: external, so nothing turns off on no data.
    CHECK(pwr_on_external_power(&s, true));
    pwr_source_add(&s, -40);
    CHECK(pwr_on_external_power(&s, false));
    CHECK(!pwr_on_external_power(&s, true));

    // One read decides alone until the second arrives.
    pwr_source_init(&s);
    pwr_source_add(&s, -30);
    CHECK(!pwr_on_external_power(&s, true));
    // Charging, or USB in with the cell full (about 0 mA).
    pwr_source_add(&s, 480);
    CHECK(pwr_on_external_power(&s, true));  // average +225
    pwr_source_add(&s, 0);
    CHECK(pwr_on_external_power(&s, true));
    pwr_source_add(&s, 2);
    CHECK(pwr_on_external_power(&s, true));
    // The threshold: an average below -10 mA is on battery, -10 itself is not.
    pwr_source_add(&s, -10);
    pwr_source_add(&s, -10);
    CHECK(pwr_on_external_power(&s, true));
    pwr_source_add(&s, -11);
    CHECK(!pwr_on_external_power(&s, true));  // -10.5
    pwr_source_add(&s, -9);
    CHECK(pwr_on_external_power(&s, true));  // -10
    // Only the last two reads count.
    pwr_source_add(&s, -200);
    pwr_source_add(&s, 300);
    CHECK(pwr_on_external_power(&s, true));
    pwr_source_add(&s, -25);
    CHECK(pwr_on_external_power(&s, true));  // (300 - 25) / 2
    pwr_source_add(&s, -25);
    CHECK(!pwr_on_external_power(&s, true));
}

static pwr_activity_t idle(void)
{
    pwr_activity_t a;
    memset(&a, 0, sizeof(a));
    return a;
}

static void test_auto_off(void)
{
    const uint32_t timeout = 30 * MIN_MS;
    pwr_auto_off_state_t st;
    pwr_activity_t act = idle();
    uint32_t left = 1;
    pwr_auto_off_init(&st, 1000);

    CHECK_EQ(pwr_auto_off_tick(&st, &act, 1000, timeout, 0, &left), PWR_AUTO_OFF_NONE);
    CHECK_EQ(left, timeout);
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 1000 + 29 * MIN_MS - 1, timeout, 0, &left), PWR_AUTO_OFF_NONE);
    CHECK_EQ(left, MIN_MS + 1);
    // The warning: the last 60 s.
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 1000 + 29 * MIN_MS, timeout, 0, &left), PWR_AUTO_OFF_WARN);
    CHECK_EQ(left, MIN_MS);
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 1000 + 30 * MIN_MS - 1, timeout, 0, &left), PWR_AUTO_OFF_WARN);
    CHECK_EQ(left, 1);
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 1000 + 30 * MIN_MS, timeout, 0, &left), PWR_AUTO_OFF_NOW);
    CHECK_EQ(left, 0);
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 1000 + 31 * MIN_MS, timeout, 0, NULL), PWR_AUTO_OFF_NOW);

    // A button press cancels the warning and starts the 30 min again.
    pwr_auto_off_init(&st, 0);
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 29 * MIN_MS + 5000, timeout, 0, &left), PWR_AUTO_OFF_WARN);
    pwr_auto_off_reset(&st, 29 * MIN_MS + 5000);
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 29 * MIN_MS + 6000, timeout, 0, &left), PWR_AUTO_OFF_NONE);
    CHECK_EQ(left, timeout - 1000);
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 59 * MIN_MS + 5000, timeout, 0, &left), PWR_AUTO_OFF_NOW);

    // Each kind of activity keeps it on and restarts the idle time.
    for (int k = 0; k < 5; k++) {
        pwr_auto_off_init(&st, 0);
        act = idle();
        CHECK_EQ(pwr_auto_off_tick(&st, &act, 29 * MIN_MS + 30000, timeout, 0, &left), PWR_AUTO_OFF_WARN);
        act.on_external_power = k == 0;
        act.connected = k == 1;  // a connected phone that is idle never triggers it
        act.surveying = k == 2;
        act.pairing_window = k == 3;
        act.ota = k == 4;
        CHECK_EQ(pwr_auto_off_tick(&st, &act, 29 * MIN_MS + 31000, timeout, 0, &left), PWR_AUTO_OFF_NONE);
        CHECK_EQ(left, 0);
        CHECK_EQ(pwr_auto_off_tick(&st, &act, 90 * MIN_MS, timeout, 0, &left), PWR_AUTO_OFF_NONE);
        act = idle();
        CHECK_EQ(pwr_auto_off_tick(&st, &act, 90 * MIN_MS + 1, timeout, 0, &left), PWR_AUTO_OFF_NONE);
        CHECK_EQ(left, timeout - 1);
    }

    // 0 disables it.
    pwr_auto_off_init(&st, 0);
    act = idle();
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 600 * MIN_MS, 0, 0, &left), PWR_AUTO_OFF_NONE);
    CHECK_EQ(left, 0);

    // An uninitialized state starts counting at the first tick.
    memset(&st, 0, sizeof(st));
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 100 * MIN_MS, timeout, 0, &left), PWR_AUTO_OFF_NONE);
    CHECK_EQ(left, timeout);

    // A timeout under the warning time warns from the start.
    pwr_auto_off_init(&st, 0);
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 0, 30000, 0, &left), PWR_AUTO_OFF_WARN);
    CHECK_EQ(left, 30000);
}

// Records held for a phone after a stop with no phone (link_records_held):
// on for up to the hold time from the stop, then the usual 30 min.
static void test_auto_off_hold(void)
{
    const uint32_t timeout = 30 * MIN_MS;
    const uint32_t hold = 120 * MIN_MS;
    pwr_auto_off_state_t st;
    pwr_activity_t act = idle();
    uint32_t left = 1;
    pwr_auto_off_init(&st, 0);

    // The survey stops at 10 min with records held: no countdown for 2 h.
    act.surveying = true;
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 10 * MIN_MS, timeout, hold, &left), PWR_AUTO_OFF_NONE);
    act = idle();
    act.holding_records = true;
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 10 * MIN_MS, timeout, hold, &left), PWR_AUTO_OFF_NONE);
    CHECK_EQ(left, 0);
    // A button press does not restart the hold time.
    pwr_auto_off_reset(&st, 60 * MIN_MS);
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 130 * MIN_MS - 1, timeout, hold, &left), PWR_AUTO_OFF_NONE);
    CHECK_EQ(left, 0);
    // The hold ends at 2 h; the 30 min count from there (the last busy
    // tick), records or not.
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 130 * MIN_MS, timeout, hold, &left), PWR_AUTO_OFF_NONE);
    CHECK_EQ(left, timeout - 1);
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 159 * MIN_MS, timeout, hold, &left), PWR_AUTO_OFF_WARN);
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 160 * MIN_MS, timeout, hold, &left), PWR_AUTO_OFF_NOW);

    // A phone collects everything after 20 min: the 30 min start then.
    pwr_auto_off_init(&st, 0);
    act = idle();
    act.holding_records = true;
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 0, timeout, hold, &left), PWR_AUTO_OFF_NONE);
    act.connected = true;
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 15 * MIN_MS, timeout, hold, &left), PWR_AUTO_OFF_NONE);
    act.connected = false;
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 20 * MIN_MS, timeout, hold, &left), PWR_AUTO_OFF_NONE);
    act = idle();
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 20 * MIN_MS + 1, timeout, hold, &left), PWR_AUTO_OFF_NONE);
    CHECK_EQ(left, timeout - 1);
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 50 * MIN_MS, timeout, hold, &left), PWR_AUTO_OFF_NOW);

    // Records held again with no survey in between: back on the window that
    // began at 0, not a new one. It ends at 2 h, then the 30 min.
    act.holding_records = true;
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 51 * MIN_MS, timeout, hold, &left), PWR_AUTO_OFF_NONE);
    CHECK_EQ(left, 0);
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 120 * MIN_MS - 1, timeout, hold, &left), PWR_AUTO_OFF_NONE);
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 120 * MIN_MS, timeout, hold, &left), PWR_AUTO_OFF_NONE);
    CHECK_EQ(left, timeout - 1);
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 150 * MIN_MS, timeout, hold, &left), PWR_AUTO_OFF_NOW);

    // A later hold (a new survey, then a stop) gets its own 2 h.
    act = idle();
    act.surveying = true;
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 290 * MIN_MS, timeout, hold, &left), PWR_AUTO_OFF_NONE);
    act = idle();
    act.holding_records = true;
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 300 * MIN_MS, timeout, hold, &left), PWR_AUTO_OFF_NONE);
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 419 * MIN_MS, timeout, hold, &left), PWR_AUTO_OFF_NONE);
    CHECK_EQ(left, 0);

    // A hold time of 0: held records do not keep the board on.
    pwr_auto_off_init(&st, 0);
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 0, timeout, 0, &left), PWR_AUTO_OFF_NONE);
    CHECK_EQ(left, timeout);
    CHECK_EQ(pwr_auto_off_tick(&st, &act, timeout, timeout, 0, &left), PWR_AUTO_OFF_NOW);
}

// Holding that drops and comes back without a survey (an update attempt
// goes to OTA and back to idle with no new stop) keeps the window it had.
static void test_auto_off_hold_flap(void)
{
    const uint32_t timeout = 30 * MIN_MS;
    const uint32_t hold = 120 * MIN_MS;
    pwr_auto_off_state_t st;
    pwr_activity_t act = idle();
    uint32_t left = 1;
    pwr_auto_off_init(&st, 0);

    act.surveying = true;
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 10 * MIN_MS, timeout, hold, &left), PWR_AUTO_OFF_NONE);
    act = idle();
    act.holding_records = true;
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 10 * MIN_MS, timeout, hold, &left), PWR_AUTO_OFF_NONE);
    // An update attempt at 60 min: not held while it runs.
    act.holding_records = false;
    act.ota = true;
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 60 * MIN_MS, timeout, hold, &left), PWR_AUTO_OFF_NONE);
    act = idle();
    act.holding_records = true;
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 61 * MIN_MS, timeout, hold, &left), PWR_AUTO_OFF_NONE);
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 130 * MIN_MS - 1, timeout, hold, &left), PWR_AUTO_OFF_NONE);
    CHECK_EQ(left, 0);
    // Still over at 2 h from the stop, not 2 h from the update.
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 130 * MIN_MS, timeout, hold, &left), PWR_AUTO_OFF_NONE);
    CHECK_EQ(left, timeout - 1);
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 160 * MIN_MS, timeout, hold, &left), PWR_AUTO_OFF_NOW);

    // Bounded: holding toggles every minute with no survey; the board still
    // turns off 2 h 30 min after the stop.
    pwr_auto_off_init(&st, 0);
    act = idle();
    act.surveying = true;
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 10 * MIN_MS, timeout, hold, &left), PWR_AUTO_OFF_NONE);
    act = idle();
    pwr_auto_off_t out = PWR_AUTO_OFF_NONE;
    uint32_t t = 10;
    for (; t <= 400 && out != PWR_AUTO_OFF_NOW; t++) {
        act.holding_records = (t % 2) == 0;
        out = pwr_auto_off_tick(&st, &act, (uint64_t)t * MIN_MS, timeout, hold, &left);
    }
    CHECK_EQ(out, PWR_AUTO_OFF_NOW);
    CHECK(t - 1 <= 160);

    // A survey after the window ran out: the new stop gets a fresh one.
    act = idle();
    act.surveying = true;
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 200 * MIN_MS, timeout, hold, &left), PWR_AUTO_OFF_NONE);
    act = idle();
    act.holding_records = true;
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 201 * MIN_MS, timeout, hold, &left), PWR_AUTO_OFF_NONE);
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 320 * MIN_MS, timeout, hold, &left), PWR_AUTO_OFF_NONE);
    CHECK_EQ(left, 0);
    CHECK_EQ(pwr_auto_off_tick(&st, &act, 321 * MIN_MS, timeout, hold, &left), PWR_AUTO_OFF_NONE);
    CHECK_EQ(left, timeout - MIN_MS);
}

static void test_critical(void)
{
    pwr_critical_t c;
    pwr_critical_init(&c);
    // Healthy: never.
    CHECK(!pwr_critical_add(&c, false, 50, 3800, 5));
    CHECK(!pwr_critical_add(&c, false, 50, 3800, 5));
    // 5% is critical, twice in a row.
    CHECK(!pwr_critical_add(&c, false, 5, 3600, 5));
    CHECK(pwr_critical_add(&c, false, 5, 3600, 5));
    CHECK(pwr_critical_add(&c, false, 4, 3600, 5));
    // One good read in between starts again.
    pwr_critical_init(&c);
    CHECK(!pwr_critical_add(&c, false, 3, 3600, 5));
    CHECK(!pwr_critical_add(&c, false, 6, 3600, 5));
    CHECK(!pwr_critical_add(&c, false, 3, 3600, 5));
    CHECK(pwr_critical_add(&c, false, 3, 3600, 5));
    // Below 3.40 V counts whatever the gauge says.
    pwr_critical_init(&c);
    CHECK(!pwr_critical_add(&c, false, 40, 3399, 5));
    CHECK(pwr_critical_add(&c, false, 40, 3399, 5));
    pwr_critical_init(&c);
    CHECK(!pwr_critical_add(&c, false, 40, 3400, 5));
    CHECK(!pwr_critical_add(&c, false, 40, 3400, 5));
    // Unknown percent and voltage are not critical.
    CHECK(!pwr_critical_add(&c, false, -1, 0, 5));
    CHECK(!pwr_critical_add(&c, false, -1, 0, 5));
    // On USB it never turns off, and USB resets the count.
    pwr_critical_init(&c);
    CHECK(!pwr_critical_add(&c, true, 1, 3300, 5));
    CHECK(!pwr_critical_add(&c, true, 1, 3300, 5));
    CHECK(!pwr_critical_add(&c, false, 1, 3300, 5));
    CHECK(!pwr_critical_add(&c, true, 1, 3300, 5));
    CHECK(!pwr_critical_add(&c, false, 1, 3300, 5));
    CHECK(pwr_critical_add(&c, false, 1, 3300, 5));
    // A threshold of 0 still catches 0% and low voltage.
    pwr_critical_init(&c);
    CHECK(!pwr_critical_add(&c, false, 1, 3600, 0));
    CHECK(!pwr_critical_add(&c, false, 1, 3600, 0));
    CHECK(!pwr_critical_add(&c, false, 0, 3600, 0));
    CHECK(pwr_critical_add(&c, false, 0, 3600, 0));
}

// A critical battery waits for a firmware update to end, down to the floor.
static void test_critical_update(void)
{
    // No update: never waits.
    CHECK(!pwr_critical_waits_for_update(false, 3600));
    CHECK(!pwr_critical_waits_for_update(false, 3200));
    CHECK(!pwr_critical_waits_for_update(false, 0));
    // During an update: waits down to the floor, and on an unknown voltage
    // (the update ends on its own within its 5 minute idle limit).
    CHECK(pwr_critical_waits_for_update(true, 3600));
    CHECK(pwr_critical_waits_for_update(true, PWR_UPDATE_FLOOR_MV));
    CHECK(pwr_critical_waits_for_update(true, 0));
    CHECK(!pwr_critical_waits_for_update(true, PWR_UPDATE_FLOOR_MV - 1));
    CHECK(!pwr_critical_waits_for_update(true, 3000));
    // The floor is below the normal cut-off, so it only matters during an update.
    CHECK(PWR_UPDATE_FLOOR_MV < PWR_CRITICAL_MV);
    // The cut-off still fires once the update ends: the critical count holds.
    pwr_critical_t c;
    pwr_critical_init(&c);
    CHECK(!pwr_critical_add(&c, false, 4, 3500, 5));
    CHECK(pwr_critical_add(&c, false, 4, 3500, 5) && pwr_critical_waits_for_update(true, 3500));
    CHECK(pwr_critical_add(&c, false, 4, 3500, 5) && !pwr_critical_waits_for_update(false, 3500));
}

static void test_drain(void)
{
    pwr_drain_t d;
    int drain = -1;
    pwr_drain_init(&d);
    CHECK(!pwr_drain_avg_ma(&d, 0, &drain));

    // Reads every 2 s at -40 mA: nothing until 2 min of history.
    uint64_t t0 = 1000000;
    uint64_t t = t0;
    for (; t < t0 + PWR_DRAIN_MIN_MS; t += 2000) {
        pwr_drain_add(&d, t, -40, false);
        CHECK(!pwr_drain_avg_ma(&d, t, &drain));
    }
    pwr_drain_add(&d, t, -40, false);
    CHECK(pwr_drain_avg_ma(&d, t, &drain));
    CHECK_EQ(drain, 40);

    // Each 30 s bucket weighs the same whatever its read count: 15 reads at
    // -100 then one dark read at -20 per bucket average to -60.
    pwr_drain_init(&d);
    t = 0;
    for (int b = 0; b < 10; b++) {
        uint64_t start = (uint64_t)b * PWR_DRAIN_BUCKET_MS;
        if (b % 2 == 0) {
            for (int i = 0; i < 15; i++) {
                pwr_drain_add(&d, start + (uint64_t)i * 2000, -100, false);
            }
        } else {
            pwr_drain_add(&d, start, -20, false);
        }
        t = start + 29000;
    }
    CHECK(pwr_drain_avg_ma(&d, t, &drain));
    CHECK_EQ(drain, 60);

    // Buckets older than 5 minutes drop out.
    pwr_drain_add(&d, 10 * PWR_DRAIN_BUCKET_MS, -200, false);  // replaces bucket 0
    CHECK(pwr_drain_avg_ma(&d, 10 * PWR_DRAIN_BUCKET_MS, &drain));
    // Buckets 1..9: 4 of -100 (2,4,6,8), 5 of -20, plus -200: (400+100+200)/10.
    CHECK_EQ(drain, 70);
    // Long after the last read nothing is in the window.
    CHECK(!pwr_drain_avg_ma(&d, 30 * PWR_DRAIN_BUCKET_MS, &drain));

    // External power clears it; the 2 min start again.
    pwr_drain_init(&d);
    for (t = 0; t <= 3 * MIN_MS; t += 2000) {
        pwr_drain_add(&d, t, -50, false);
    }
    CHECK(pwr_drain_avg_ma(&d, t - 2000, &drain));
    pwr_drain_add(&d, t, 300, true);
    CHECK(!pwr_drain_avg_ma(&d, t, &drain));
    uint64_t back = t + 2000;
    for (t = back; t < back + PWR_DRAIN_MIN_MS; t += 30000) {  // dark: a read every 30 s
        pwr_drain_add(&d, t, -30, false);
        CHECK(!pwr_drain_avg_ma(&d, t, &drain));
    }
    pwr_drain_add(&d, back + PWR_DRAIN_MIN_MS, -30, false);
    CHECK(pwr_drain_avg_ma(&d, back + PWR_DRAIN_MIN_MS, &drain));
    CHECK_EQ(drain, 30);

    // Not a drain (charging read while counted as on battery): no estimate.
    pwr_drain_init(&d);
    for (t = 0; t <= 3 * MIN_MS; t += 2000) {
        pwr_drain_add(&d, t, 5, false);
    }
    CHECK(!pwr_drain_avg_ma(&d, t - 2000, &drain));
    // A tiny drain rounds to at least 1 mA.
    pwr_drain_init(&d);
    for (t = 0; t <= 3 * MIN_MS; t += 2000) {
        pwr_drain_add(&d, t, (t / 2000) % 4 == 0 ? -1 : 0, false);
    }
    CHECK(pwr_drain_avg_ma(&d, t - 2000, &drain));
    CHECK_EQ(drain, 1);
}

static void test_time_left(void)
{
    // 80% of 1100 mAh at 40 mA: 22 h.
    CHECK_EQ(pwr_time_left_min(80, 1100, 40), 22 * 60);
    // 100% at 130 mA: 8.46 h rounds to 8 h; at 120 mA 9.17 h to 9 h.
    CHECK_EQ(pwr_time_left_min(100, 1100, 130), 8 * 60);
    CHECK_EQ(pwr_time_left_min(100, 1100, 120), 9 * 60);
    // 1 h 30 min rounds up to 2 h, 1 h 29 min down to 1 h.
    CHECK_EQ(pwr_time_left_min(50, 1100, 366), 120);  // 90.2 min
    CHECK_EQ(pwr_time_left_min(50, 1100, 370), 60);   // 89.2 min
    // Below 1 h: 10 min steps.
    CHECK_EQ(pwr_time_left_min(9, 1100, 130), 50);   // 45.7 min
    CHECK_EQ(pwr_time_left_min(9, 1100, 240), 20);   // 24.75 min
    CHECK_EQ(pwr_time_left_min(9, 1100, 220), 30);   // 27 min
    CHECK_EQ(pwr_time_left_min(1, 1100, 300), 10);   // 2.2 min: at least 10
    CHECK_EQ(pwr_time_left_min(0, 1100, 300), 10);
    CHECK_EQ(pwr_time_left_min(9, 1100, 100), 60);   // 59.4 min rounds to 1 h
    // Unknown inputs.
    CHECK_EQ(pwr_time_left_min(-1, 1100, 40), 0);
    CHECK_EQ(pwr_time_left_min(50, 0, 40), 0);
    CHECK_EQ(pwr_time_left_min(50, 1100, 0), 0);
    CHECK_EQ(pwr_time_left_min(50, 1100, -5), 0);
    // Over 100% is clamped.
    CHECK_EQ(pwr_time_left_min(120, 1100, 110), 10 * 60);
    // A huge battery at 1 mA does not overflow.
    CHECK_EQ(pwr_time_left_min(100, 20000, 1), 20000u * 60u);
}

static void test_release(void)
{
    pwr_release_t r;
    pwr_release_init(&r);
    CHECK(!pwr_release_poll(&r, true, 0));
    CHECK(!pwr_release_poll(&r, false, 100));
    CHECK(!pwr_release_poll(&r, false, 100 + PWR_RELEASE_MS - 1));
    // A bounce back down starts the count again.
    CHECK(!pwr_release_poll(&r, true, 100 + PWR_RELEASE_MS - 1));
    CHECK(!pwr_release_poll(&r, false, 150));
    CHECK(!pwr_release_poll(&r, false, 150 + PWR_RELEASE_MS - 1));
    CHECK(pwr_release_poll(&r, false, 150 + PWR_RELEASE_MS));
    CHECK(pwr_release_poll(&r, false, 1000));
}

static void test_wake(void)
{
    const uint32_t hold = 1500;
    pwr_release_t r;

    // Held through the on-hold time: start.
    pwr_release_init(&r);
    uint32_t t;
    pwr_wake_t w = PWR_WAKE_WAIT;
    for (t = 200; t <= 2000 && w == PWR_WAKE_WAIT; t += 10) {
        w = pwr_wake_poll(&r, true, t, hold);
    }
    CHECK_EQ(w, PWR_WAKE_BOOT);
    CHECK_EQ(t - 10, hold);

    // A pocket bump: let go at 600 ms, back to sleep once it reads released.
    pwr_release_init(&r);
    w = PWR_WAKE_WAIT;
    for (t = 200; t <= 3000 && w == PWR_WAKE_WAIT; t += 10) {
        w = pwr_wake_poll(&r, t < 600, t, hold);
    }
    CHECK_EQ(w, PWR_WAKE_SLEEP);
    CHECK_EQ(t - 10, 600 + PWR_RELEASE_MS);

    // Let go just before the on-hold time: a release that has not settled at
    // 1.5 s still goes back to sleep.
    pwr_release_init(&r);
    w = PWR_WAKE_WAIT;
    for (t = 200; t <= 3000 && w == PWR_WAKE_WAIT; t += 10) {
        w = pwr_wake_poll(&r, t < 1490, t, hold);
    }
    CHECK_EQ(w, PWR_WAKE_SLEEP);

    // The wake after a stuck button (armed for release): already up.
    pwr_release_init(&r);
    CHECK_EQ(pwr_wake_poll(&r, false, 150, hold), PWR_WAKE_WAIT);
    CHECK_EQ(pwr_wake_poll(&r, false, 150 + PWR_RELEASE_MS, hold), PWR_WAKE_SLEEP);

    // Bounce at the threshold: keep waiting, then start once held again.
    pwr_release_init(&r);
    CHECK_EQ(pwr_wake_poll(&r, true, 1400, hold), PWR_WAKE_WAIT);
    CHECK_EQ(pwr_wake_poll(&r, false, 1500, hold), PWR_WAKE_WAIT);
    CHECK_EQ(pwr_wake_poll(&r, true, 1510, hold), PWR_WAKE_BOOT);
}

int main(void)
{
    test_source();
    test_auto_off();
    test_auto_off_hold();
    test_auto_off_hold_flap();
    test_critical();
    test_critical_update();
    test_drain();
    test_time_left();
    test_release();
    test_wake();
    if (s_failures) {
        printf("power: %d of %d checks FAILED\n", s_failures, s_checks);
        return 1;
    }
    printf("power: OK (%d checks)\n", s_checks);
    return 0;
}
