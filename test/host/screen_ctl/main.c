// Host tests for the screen controller: every row of the button map that the
// controller owns (dark, ambient, lit pages, pairing window, update, confirm,
// turning off, auto-off warning), the timeout to ambient or dark, external
// power coming and going, and the off hold with its pocket guard.
//
// The tests are split by topic: test_buttons.c and test_power.c, plus the
// events and the fill here; rig.c is the shared task loop.

#include <stdio.h>

#include "rig.h"

static void test_events_wake(void)
{
    rig_t r;
    rig_init(&r, true, AMBIENT);
    next_press(&r);
    CHECK_EQ(r.c.page, DM_PAGE_SCOUT);
    run(&r, TIMEOUT);
    CHECK_EQ(r.c.light, SC_DARK);
    // An error wakes it on the Status page.
    r.cur.error = true;
    run(&r, TICK);
    CHECK_EQ(r.c.light, SC_LIT);
    CHECK_EQ(r.c.page, DM_PAGE_STATUS);

    // An event while lit on another page goes to Status...
    rig_init(&r, true, AMBIENT);
    next_press(&r);
    r.cur.window_left_ms = 60000;
    r.cur.pairable = true;
    run(&r, TICK);
    CHECK_EQ(r.c.page, DM_PAGE_STATUS);
    // ...but BOOT going down keeps the page (the hold panel shows on any).
    rig_init(&r, true, AMBIENT);
    next_press(&r);
    ev(&r, SC_EV_BOOT_DOWN);
    r.cur.boot_held = true;
    run(&r, TICK);
    CHECK_EQ(r.c.page, DM_PAGE_SCOUT);

    // The keep-on states hold the screen lit.
    rig_init(&r, true, AMBIENT);
    r.cur.window_left_ms = 60000;
    run(&r, 3 * TIMEOUT);
    CHECK_EQ(r.c.light, SC_LIT);
    rig_init(&r, true, AMBIENT);
    r.cur.state = DM_STATE_OTA;
    r.cur.connections = 1;
    run(&r, 3 * TIMEOUT);
    CHECK_EQ(r.c.light, SC_LIT);
    // An update with no phone does not.
    r.cur.connections = 0;
    run(&r, TIMEOUT + TICK);
    CHECK_EQ(r.c.light, SC_DARK);

    // Low battery: the toast, on the Status page, lit.
    rig_init(&r, true, AMBIENT);
    run(&r, TIMEOUT);
    r.cur.battery_percent = 10;
    run(&r, TICK);
    CHECK_EQ(r.c.light, SC_LIT);
    CHECK_EQ(r.cur.toast, DM_TOAST_LOW_BATTERY);
    run(&r, dm_toast_ms(DM_TOAST_LOW_BATTERY));
    CHECK_EQ(r.cur.toast, DM_TOAST_NONE);
}

static void test_fill(void)
{
    rig_t r;
    rig_init(&r, true, AMBIENT);
    r.c.toast = DM_TOAST_PAIRED;
    r.c.toast_until_ms = r.now + 100000;
    dm_input_t in = idle_input();
    sc_fill(&r.c, &in, r.now);
    CHECK_EQ(in.toast, DM_TOAST_PAIRED);
    CHECK(!in.turning_off);
    CHECK_EQ(in.off_reason, DM_OFF_NONE);
    // No toast unless lit.
    r.c.light = SC_AMBIENT;
    sc_fill(&r.c, &in, r.now);
    CHECK_EQ(in.toast, DM_TOAST_NONE);
    // The confirm countdown never wraps.
    r.c.confirm = true;
    r.c.confirm_until_ms = r.now - 1;
    sc_fill(&r.c, &in, r.now);
    CHECK(in.confirm_off);
    CHECK_EQ(in.confirm_left_ms, 0);
}

int main(void)
{
    test_start_and_timeout();
    test_dimming_resets_page_and_toast();
    test_paging();
    test_wake_press_is_consumed();
    test_boot_seen_by_sample_first();
    test_boot_screen_off();
    test_boot_ignored();
    test_next_ignored();
    test_off_hold();
    test_confirm();
    test_auto_off_warning();
    test_power_off_requests();
    test_external_power();
    test_events_wake();
    test_fill();
    if (g_failures != 0) {
        fprintf(stderr, "screen_ctl: %d of %d checks failed\n", g_failures, g_checks);
        return 1;
    }
    printf("screen_ctl: OK (%d checks)\n", g_checks);
    return 0;
}
