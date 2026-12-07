// Host tests for the screen controller's buttons: start and timeout,
// paging, the consumed wake press, BOOT as screen off, and the states where
// a button is ignored.

#include "rig.h"

void test_start_and_timeout(void)
{
    rig_t r;
    rig_init(&r, true, AMBIENT);
    CHECK_EQ(r.c.light, SC_LIT);
    CHECK_EQ(r.c.page, DM_PAGE_STATUS);
    run(&r, TIMEOUT - TICK);
    CHECK_EQ(r.c.light, SC_LIT);
    run(&r, TICK);
    CHECK_EQ(r.c.light, SC_DARK);  // on battery
    CHECK_EQ(sc_backlight_step(&r.c, 12), 0);

    // On external power it dims instead, and only to the ambient step.
    rig_init(&r, true, AMBIENT);
    r.cur.on_external_power = true;
    run(&r, TIMEOUT);
    CHECK_EQ(r.c.light, SC_AMBIENT);
    CHECK_EQ(sc_backlight_step(&r.c, 12), AMBIENT);

    // Ambient step 0: dark on USB too.
    rig_init(&r, true, 0);
    r.cur.on_external_power = true;
    run(&r, TIMEOUT);
    CHECK_EQ(r.c.light, SC_DARK);

    rig_init(&r, true, AMBIENT);
    CHECK_EQ(sc_backlight_step(&r.c, 12), 12);
}

void test_dimming_resets_page_and_toast(void)
{
    rig_t r;
    rig_init(&r, true, AMBIENT);
    r.cur.on_external_power = true;
    next_press(&r);
    CHECK_EQ(r.c.page, DM_PAGE_SCOUT);
    r.c.toast = DM_TOAST_PAIRED;
    r.c.toast_until_ms = r.now + 100000;
    run(&r, TIMEOUT);
    CHECK_EQ(r.c.light, SC_AMBIENT);
    CHECK_EQ(r.c.page, DM_PAGE_STATUS);
    CHECK_EQ(r.c.toast, DM_TOAST_NONE);
}

void test_paging(void)
{
    rig_t r;
    rig_init(&r, true, AMBIENT);
    next_press(&r);
    CHECK_EQ(r.c.page, DM_PAGE_SCOUT);  // not surveying: Survey is skipped
    next_press(&r);
    CHECK_EQ(r.c.page, DM_PAGE_STATUS);

    r.cur.state = DM_STATE_SURVEYING;
    run(&r, TICK);
    next_press(&r);
    CHECK_EQ(r.c.page, DM_PAGE_SURVEY);
    next_press(&r);
    CHECK_EQ(r.c.page, DM_PAGE_SCOUT);
    next_press(&r);
    CHECK_EQ(r.c.page, DM_PAGE_STATUS);

    // The survey ends while its page is up: back to Status.
    next_press(&r);
    CHECK_EQ(r.c.page, DM_PAGE_SURVEY);
    r.cur.state = DM_STATE_IDLE;
    run(&r, TICK);
    CHECK_EQ(r.c.page, DM_PAGE_STATUS);

    // A press keeps the screen on for another timeout.
    run(&r, TIMEOUT - 2 * TICK);
    next_press(&r);
    run(&r, TIMEOUT - 4 * TICK);
    CHECK_EQ(r.c.light, SC_LIT);
}

void test_wake_press_is_consumed(void)
{
    rig_t r;
    rig_init(&r, true, AMBIENT);
    run(&r, TIMEOUT);
    CHECK_EQ(r.c.light, SC_DARK);

    // A press on a dark screen only wakes it, on the Status page.
    next_press(&r);
    CHECK_EQ(r.c.light, SC_LIT);
    CHECK_EQ(r.c.page, DM_PAGE_STATUS);
    // The next press is a normal one.
    next_press(&r);
    CHECK_EQ(r.c.page, DM_PAGE_SCOUT);

    // A hold that woke the screen never turns it off (the pocket guard).
    run(&r, TIMEOUT);
    CHECK_EQ(r.c.light, SC_DARK);
    next_hold(&r, 10000);
    CHECK(!r.c.turning_off);
    CHECK_EQ(r.c.light, SC_LIT);
    CHECK_EQ(r.c.off_hold_ms, 0);

    // The same from ambient.
    rig_init(&r, true, AMBIENT);
    r.cur.on_external_power = true;
    run(&r, TIMEOUT);
    CHECK_EQ(r.c.light, SC_AMBIENT);
    next_hold(&r, 4000);
    CHECK(!r.c.turning_off);
    CHECK_EQ(r.c.light, SC_LIT);

    // BOOT on a dark screen wakes it; its release does not turn it off again.
    rig_init(&r, true, AMBIENT);
    run(&r, TIMEOUT);
    boot_press(&r);
    CHECK_EQ(r.c.light, SC_LIT);
    run(&r, TICK);
    CHECK_EQ(r.c.light, SC_LIT);
    // The next BOOT press does.
    boot_press(&r);
    CHECK_EQ(r.c.light, SC_DARK);
}

void test_boot_seen_by_sample_first(void)
{
    // ui_io sets the held state before it queues the event: the sample can
    // see BOOT down (an event that wakes the screen) before BOOT_DOWN arrives.
    rig_t r;
    rig_init(&r, true, AMBIENT);
    run(&r, TIMEOUT);
    CHECK_EQ(r.c.light, SC_DARK);
    r.cur.boot_held = true;
    r.cur.held_ms = 50;
    r.now += TICK;
    tick(&r);
    CHECK_EQ(r.c.light, SC_LIT);
    ev(&r, SC_EV_BOOT_DOWN);
    r.cur.boot_held = false;
    ev(&r, SC_EV_BOOT_PRESS);
    run(&r, TICK);
    CHECK_EQ(r.c.light, SC_LIT);  // that press only woke it
    boot_press(&r);
    CHECK_EQ(r.c.light, SC_DARK);
}

void test_boot_screen_off(void)
{
    rig_t r;
    rig_init(&r, true, AMBIENT);
    next_press(&r);
    boot_press(&r);
    CHECK_EQ(r.c.light, SC_DARK);
    CHECK_EQ(r.c.page, DM_PAGE_STATUS);

    // On USB: fully dark, not ambient, until the next button...
    rig_init(&r, true, AMBIENT);
    r.cur.on_external_power = true;
    run(&r, TICK);
    boot_press(&r);
    CHECK_EQ(r.c.light, SC_DARK);
    run(&r, 60000);
    CHECK_EQ(r.c.light, SC_DARK);
    next_press(&r);
    CHECK_EQ(r.c.light, SC_LIT);
    run(&r, TIMEOUT);
    CHECK_EQ(r.c.light, SC_AMBIENT);  // and then the timeout dims it again

    // ...or an event...
    boot_press(&r);  // wakes from ambient
    boot_press(&r);
    CHECK_EQ(r.c.light, SC_DARK);
    r.cur.bonds = 2;  // a new bond
    run(&r, TICK);
    CHECK_EQ(r.c.light, SC_LIT);
    CHECK_EQ(r.c.toast, DM_TOAST_PAIRED);

    // ...or a replug.
    boot_press(&r);
    CHECK_EQ(r.c.light, SC_DARK);
    r.cur.on_external_power = false;
    run(&r, TICK);
    CHECK_EQ(r.c.light, SC_DARK);
    r.cur.on_external_power = true;
    run(&r, TICK);
    CHECK_EQ(r.c.light, SC_AMBIENT);
}

void test_boot_ignored(void)
{
    rig_t r;
    // Pairing window: it keeps the screen on.
    rig_init(&r, true, AMBIENT);
    r.cur.window_left_ms = 50000;
    run(&r, TICK);
    boot_press(&r);
    CHECK_EQ(r.c.light, SC_LIT);
    run(&r, 2 * TIMEOUT);
    CHECK_EQ(r.c.light, SC_LIT);

    // Update.
    rig_init(&r, true, AMBIENT);
    r.cur.state = DM_STATE_OTA;
    r.cur.connections = 1;
    run(&r, TICK);
    boot_press(&r);
    CHECK_EQ(r.c.light, SC_LIT);

    // Starting.
    rig_init(&r, true, AMBIENT);
    r.cur.ready = false;
    r.prev.ready = false;
    boot_press(&r);
    CHECK_EQ(r.c.light, SC_LIT);
}

void test_next_ignored(void)
{
    rig_t r;
    // Starting: no page change, no off hold.
    rig_init(&r, true, AMBIENT);
    r.cur.ready = false;
    r.prev.ready = false;
    next_press(&r);
    CHECK_EQ(r.c.page, DM_PAGE_STATUS);
    next_hold(&r, 4000);
    CHECK(!r.c.turning_off);

    // Update: no page change; the hold shows "Can't turn off" and never
    // turns it off.
    rig_init(&r, true, AMBIENT);
    r.cur.state = DM_STATE_OTA;
    run(&r, TICK);
    next_press(&r);
    CHECK_EQ(r.c.page, DM_PAGE_STATUS);
    ev(&r, SC_EV_NEXT_DOWN);
    run(&r, 1000);
    CHECK(r.c.off_blocked);
    CHECK(r.cur.off_blocked);
    CHECK(r.cur.off_hold_ms >= 800);
    run(&r, 5000);
    CHECK(!r.c.turning_off);
    CHECK(r.c.off_blocked);
    ev(&r, SC_EV_NEXT_UP);
    run(&r, TICK);
    CHECK(!r.cur.off_blocked);
    CHECK_EQ(r.cur.off_hold_ms, 0);
}
