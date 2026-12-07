// Host tests for the screen's power side: the hold, confirm and blocked
// panels, the turning-off and starting screens, and when the screen wakes,
// shows a toast or stays on.

#include <string.h>

#include "check.h"
#include "display_model.h"
#include "view_helpers.h"

// A panel hides every body group it touches, never half of one.
void test_panels(void)
{
    dm_view_t v = build_id("hold_off");
    CHECK(has(&v, DM_SYM_POWER " Keep holding"));
    CHECK(has(&v, "The survey stops."));
    CHECK(has(&v, "212"));       // the BLE count ends above the panel
    CHECK(!has(&v, "+0 /min"));  // its delta would be cut
    CHECK(!has(&v, "Last sent"));
    CHECK(!has(&v, "2.4"));
    CHECK_EQ(v.bars[v.bar_count - 1].permille, 440);
    for (int i = 0; i < v.box_count; i++) {
        CHECK(v.boxes[i].y < 186 || v.boxes[i].y > 268 || v.boxes[i].group == DM_GROUP_PANEL);
    }

    dm_input_t in = scenario_input(scenario("hold_off"));
    in.off_hold_ms = 499;
    CHECK_EQ(build(&in, DM_PAGE_STATUS).panel, DM_PANEL_NONE);
    in.state = DM_STATE_IDLE;
    in.off_hold_ms = 3000;
    v = build(&in, DM_PAGE_STATUS);
    CHECK(!has(&v, "The survey stops."));
    CHECK_EQ(v.bars[v.bar_count - 1].permille, 1000);

    v = build_id("v_updating_hold");
    CHECK(has(&v, "Can't turn off"));
    CHECK(has(&v, "during an update."));
    CHECK(!has(&v, "restarts by itself."));
    in = scenario_input(scenario("updating"));
    in.off_hold_ms = 2000;  // not blocked, but no off panel during an update
    CHECK_EQ(build(&in, DM_PAGE_STATUS).panel, DM_PANEL_NONE);

    v = build_id("hold_pair");
    CHECK(has(&v, "Keep holding"));
    CHECK(has(&v, "to pair."));
    CHECK(!has(&v, "Survey"));  // the last-survey block is under it
    CHECK(has(&v, "Network Survey."));
    CHECK_EQ(v.bars[0].permille, 600);
    v = build_id("v_hold_pair_erase");
    CHECK(has(&v, "erase pairings"));
    CHECK_EQ(v.bars[0].rgb, dm_tone_rgb(DM_TONE_WARN));
    CHECK_EQ(v.bars[0].permille, 430);
    in = scenario_input(scenario("v_hold_pair_erase"));
    in.held_ms = 10000;
    v = build(&in, DM_PAGE_STATUS);
    CHECK(has(&v, "Erasing pairings"));
    in.held_at_boot = false;
    in.held_ms = 4000;
    v = build(&in, DM_PAGE_STATUS);
    CHECK(has(&v, "Pairing is open."));
    in.held_ms = 200;
    CHECK_EQ(build(&in, DM_PAGE_STATUS).panel, DM_PANEL_NONE);  // a short press shows nothing

    v = build_id("auto_off_warning");
    CHECK(has(&v, "turns off in 0:59."));
    CHECK(!has(&v, "Survey"));
    CHECK(has(&v, "Scout to connect."));
    CHECK_EQ(v.bars[0].permille, 983);

    v = build_id("low_battery");
    CHECK(has(&v, DM_SYM_BATTERY_1));
    CHECK(has(&v, " Battery 9%"));
    CHECK(has(&v, "About 20 min left."));
    CHECK(has(&v, "Plug in USB-C."));
    CHECK(!has(&v, "+0 /min"));
    CHECK(has(&v, "+40 /min"));
    in = scenario_input(scenario("low_battery"));
    in.time_left_min = -1;
    v = build(&in, DM_PAGE_STATUS);
    CHECK(!has_prefix(&v, "About"));

    v = build_id("toast");
    CHECK(has(&v, "Paired. Ready to"));
    CHECK(has(&v, "use with the app."));
    v = build_id("v_toast_erased");
    CHECK(has(&v, "Pairings erased."));
    CHECK(!has(&v, "In Network Survey,"));
    CHECK(has(&v, "No phone paired yet."));

    // One panel at a time: a hold beats a toast.
    in = scenario_input(scenario("toast"));
    in.boot_held = true;
    in.held_ms = 1000;
    CHECK_EQ(build(&in, DM_PAGE_STATUS).panel, DM_PANEL_HOLD_PAIR);
    // No toast and no BOOT panel during an update.
    in = scenario_input(scenario("updating"));
    in.toast = DM_TOAST_PAIRED;
    in.boot_held = true;
    in.held_ms = 1000;
    CHECK_EQ(build(&in, DM_PAGE_STATUS).panel, DM_PANEL_NONE);
    // Panels show on the other pages too.
    in = scenario_input(scenario("hold_off"));
    v = build(&in, DM_PAGE_SCOUT);
    CHECK_EQ(v.panel, DM_PANEL_HOLD_OFF);
    CHECK(!has(&v, "Up for"));
}

void test_power_screens(void)
{
    dm_view_t v = build_id("confirm_off");
    CHECK(has(&v, DM_SYM_POWER));
    CHECK(has(&v, "Turn off?"));
    CHECK(has(&v, "23% of this survey"));
    CHECK(has(&v, "Cancels in 8 s"));
    CHECK(!has(&v, "Phone away"));  // no band
    CHECK(has(&v, "1:02:34"));      // the status bar stays
    CHECK_EQ(v.bars[0].permille, 800);
    CHECK_EQ(v.bars[0].h, 4);

    v = build_id("turning_off");
    CHECK(has(&v, "Turning off"));
    CHECK(has(&v, "No phone for 30 min."));
    CHECK(has(&v, "Hold " DM_SYM_POWER " for 2 s to"));
    CHECK(has(&v, "GPS stays powered."));
    CHECK(!has_prefix(&v, DM_SYM_BATTERY_FULL));
    v = build_id("v_turning_off_battery");
    CHECK(has(&v, "Battery empty."));
    CHECK(has(&v, "Charge it, then hold"));
    dm_input_t in = scenario_input(scenario("turning_off"));
    in.off_reason = DM_OFF_MANUAL;
    in.gps_seen = false;
    v = build(&in, DM_PAGE_STATUS);
    CHECK(!has(&v, "No phone for 30 min."));
    CHECK(!has(&v, "GPS stays powered."));
    CHECK(has(&v, "turn it on."));
    in.off_reason = DM_OFF_NO_PHONE;
    in.auto_off_min = 120;
    v = build(&in, DM_PAGE_STATUS);
    CHECK(has(&v, "No phone for 2 h."));
}

// --- wake, toasts, keep on ---

void test_wake(void)
{
    dm_input_t prev = scenario_base(), cur = scenario_base();
    CHECK(!dm_should_wake(&prev, &cur));

    // Routine changes do not wake the screen: connections and surveys come
    // and go often (Android connects only while it needs the Scout).
    cur.connections = 1;
    cur.state = DM_STATE_SURVEYING;
    cur.frames_per_s = 300;
    CHECK(!dm_should_wake(&prev, &cur));

    cur = scenario_base();
    cur.state = DM_STATE_OTA;
    CHECK(dm_should_wake(&prev, &cur));
    CHECK(!dm_keep_on(&cur));  // no phone: the update waits, the screen need not
    cur.connections = 1;
    CHECK(dm_keep_on(&cur));

    // A held BOOT keeps the screen on, but not forever (a stuck button).
    cur = scenario_base();
    cur.boot_held = true;
    cur.held_ms = 9000;
    CHECK(dm_keep_on(&cur));
    cur.held_ms = DM_HOLD_KEEP_ON_MS;
    CHECK(!dm_keep_on(&cur));

    // Before BLE is up the bond count reads 0, then jumps to the real one:
    // that is not a new pairing.
    prev = scenario_base();
    prev.ready = false;
    prev.bonds = 0;
    prev.pairable = true;
    cur = scenario_base();
    CHECK(!dm_should_wake(&prev, &cur));
    CHECK_EQ(dm_toast_for(&prev, &cur), DM_TOAST_NONE);

    prev = scenario_base();
    cur = scenario_base();
    cur.window_left_ms = 60000;
    cur.pairable = true;
    CHECK(dm_should_wake(&prev, &cur));
    CHECK(dm_keep_on(&cur));
    prev = cur;
    cur.window_left_ms = 59000;
    CHECK(!dm_should_wake(&prev, &cur));

    // Pairing succeeded: a new bond.
    prev = scenario_base();
    cur = scenario_base();
    cur.bonds = 2;
    CHECK(dm_should_wake(&prev, &cur));
    CHECK_EQ(dm_toast_for(&prev, &cur), DM_TOAST_PAIRED);
    cur.bonds = 0;
    CHECK_EQ(dm_toast_for(&prev, &cur), DM_TOAST_BONDS_WIPED);
    CHECK(dm_should_wake(&prev, &cur));

    cur = scenario_base();
    cur.error = true;
    CHECK(dm_should_wake(&prev, &cur));
    CHECK(!dm_keep_on(&cur));

    // Battery crossing 10 % wakes once, with the low-battery panel; not
    // while charging.
    cur = scenario_base();
    prev.battery_percent = 11;
    cur.battery_percent = 10;
    CHECK(dm_should_wake(&prev, &cur));
    CHECK_EQ(dm_toast_for(&prev, &cur), DM_TOAST_LOW_BATTERY);
    prev.battery_percent = 10;
    cur.battery_percent = 9;
    CHECK(!dm_should_wake(&prev, &cur));
    CHECK_EQ(dm_toast_for(&prev, &cur), DM_TOAST_NONE);
    prev.battery_percent = 11;
    cur.charging = true;
    CHECK(!dm_should_wake(&prev, &cur));

    CHECK_EQ(dm_toast_ms(DM_TOAST_PAIRED), 4000);
    CHECK_EQ(dm_toast_ms(DM_TOAST_BONDS_WIPED), 4000);
    CHECK_EQ(dm_toast_ms(DM_TOAST_LOW_BATTERY), 6000);
    CHECK_EQ(dm_toast_ms(DM_TOAST_NONE), 0);
}
