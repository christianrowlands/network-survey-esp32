// Host tests for the screen controller's power side: the off hold with its
// pocket guard, the confirm screen, the auto-off warning, the policy's
// turn-offs, and external power coming and going.

#include "rig.h"

void test_off_hold(void)
{
    rig_t r;
    rig_init(&r, true, AMBIENT);
    ev(&r, SC_EV_NEXT_DOWN);
    run(&r, 1000);
    CHECK(r.cur.off_hold_ms >= 800 && r.cur.off_hold_ms <= 1000);
    CHECK(!r.cur.off_blocked);
    // Let go early: canceled, and no page turn (no NEXT for a hold).
    ev(&r, SC_EV_NEXT_UP);
    run(&r, TICK);
    CHECK_EQ(r.cur.off_hold_ms, 0);
    CHECK_EQ(r.c.page, DM_PAGE_STATUS);
    CHECK(!r.c.turning_off);

    // Held to the end: turns off, no confirm when nothing would be lost.
    next_hold(&r, OFF_HOLD);
    CHECK(r.c.turning_off);
    CHECK(r.cur.turning_off);
    CHECK_EQ(r.cur.off_reason, DM_OFF_MANUAL);
    CHECK_EQ(r.c.light, SC_LIT);

    // Surveying with the phone near: still no confirm.
    rig_init(&r, true, AMBIENT);
    r.cur.state = DM_STATE_SURVEYING;
    r.cur.connections = 1;
    r.cur.buffered_percent = 5;
    run(&r, TICK);
    next_hold(&r, OFF_HOLD);
    CHECK(r.c.turning_off);

    // Nothing buffered with the phone away: no confirm either.
    rig_init(&r, true, AMBIENT);
    r.cur.state = DM_STATE_SURVEYING;
    r.cur.orphan_left_ms = 200000;
    run(&r, TICK);
    next_hold(&r, OFF_HOLD);
    CHECK(r.c.turning_off);

    // The hold keeps the screen lit past the timeout.
    rig_init(&r, true, AMBIENT);
    run(&r, TIMEOUT - 1000);
    ev(&r, SC_EV_NEXT_DOWN);
    run(&r, 2000);
    CHECK_EQ(r.c.light, SC_LIT);
    ev(&r, SC_EV_NEXT_UP);
    CHECK(!r.c.turning_off);

    // Without soft-off the hold does nothing.
    rig_init(&r, false, AMBIENT);
    next_hold(&r, 6000);
    CHECK(!r.c.turning_off);
    CHECK_EQ(r.cur.off_hold_ms, 0);

    // In the pairing window the hold still turns it off.
    rig_init(&r, true, AMBIENT);
    r.cur.window_left_ms = 50000;
    r.cur.pairable = true;
    run(&r, TICK);
    next_hold(&r, OFF_HOLD);
    CHECK(r.c.turning_off);
}

static void surveying_away(rig_t *r)
{
    r->cur.state = DM_STATE_SURVEYING;
    r->cur.orphan_left_ms = 200000;
    r->cur.buffered_percent = 30;
    run(r, TICK);
}

void test_confirm(void)
{
    rig_t r;
    rig_init(&r, true, AMBIENT);
    surveying_away(&r);
    CHECK(sc_data_at_risk(&r.cur));
    ev(&r, SC_EV_NEXT_DOWN);
    run(&r, OFF_HOLD);
    CHECK(r.c.confirm);
    CHECK(r.cur.confirm_off);
    CHECK(!r.c.turning_off);
    CHECK(r.cur.confirm_left_ms > CONFIRM - 1000 && r.cur.confirm_left_ms <= CONFIRM);
    // Holding on does nothing more, and letting go of that hold neither.
    run(&r, 2000);
    ev(&r, SC_EV_NEXT_UP);
    run(&r, TICK);
    CHECK(r.c.confirm);
    CHECK(!r.c.turning_off);
    // A fresh press turns it off on release.
    ev(&r, SC_EV_NEXT_DOWN);
    run(&r, TICK);
    CHECK(!r.c.turning_off);
    ev(&r, SC_EV_NEXT_PRESS);
    ev(&r, SC_EV_NEXT_UP);
    CHECK(r.c.turning_off);
    CHECK_EQ(r.c.off_reason, DM_OFF_MANUAL);

    // BOOT cancels, and its release does not turn the screen off.
    rig_init(&r, true, AMBIENT);
    surveying_away(&r);
    next_hold(&r, OFF_HOLD + TICK);
    CHECK(r.c.confirm);
    boot_press(&r);
    CHECK(!r.c.confirm);
    CHECK(!r.cur.confirm_off);
    CHECK_EQ(r.c.light, SC_LIT);
    CHECK(!r.c.turning_off);

    // Nobody answers: it cancels itself, and the screen stays lit through it.
    rig_init(&r, true, AMBIENT);
    surveying_away(&r);
    next_hold(&r, OFF_HOLD + TICK);
    CHECK(r.c.confirm);
    run(&r, CONFIRM - 2 * TICK);
    CHECK(r.c.confirm);
    run(&r, 2 * TICK);
    CHECK(!r.c.confirm);
    CHECK_EQ(r.cur.confirm_left_ms, 0);
    CHECK_EQ(r.c.light, SC_LIT);
    CHECK(!r.c.turning_off);

    // A short press on the confirm screen is the fresh press too.
    rig_init(&r, true, AMBIENT);
    surveying_away(&r);
    next_hold(&r, OFF_HOLD + TICK);
    next_press(&r);
    CHECK(r.c.turning_off);
}

void test_auto_off_warning(void)
{
    rig_t r;
    rig_init(&r, true, AMBIENT);
    run(&r, TIMEOUT);
    CHECK_EQ(r.c.light, SC_DARK);
    // The warning wakes the screen and keeps it on.
    r.auto_off_left_ms = 60000;
    run(&r, TICK);
    CHECK_EQ(r.c.light, SC_LIT);
    run(&r, TIMEOUT + 1000);
    CHECK_EQ(r.c.light, SC_LIT);
    // A press cancels it (display.c restarts the idle time) without turning
    // the page; the press's hold does not count as an off hold.
    ev(&r, SC_EV_NEXT_DOWN);
    r.auto_off_left_ms = 0;
    run(&r, TICK);
    ev(&r, SC_EV_NEXT_PRESS);
    ev(&r, SC_EV_NEXT_UP);
    CHECK_EQ(r.c.page, DM_PAGE_STATUS);
    CHECK_EQ(r.c.light, SC_LIT);

    // BOOT cancels it too and does not turn the screen off.
    r.auto_off_left_ms = 30000;
    run(&r, TICK);
    ev(&r, SC_EV_BOOT_DOWN);
    r.auto_off_left_ms = 0;
    ev(&r, SC_EV_BOOT_PRESS);
    run(&r, TICK);
    CHECK_EQ(r.c.light, SC_LIT);

    // The warning ran out: the policy turns it off.
    r.power_off = DM_OFF_NO_PHONE;
    run(&r, TICK);
    CHECK(r.c.turning_off);
    CHECK_EQ(r.cur.off_reason, DM_OFF_NO_PHONE);
}

void test_power_off_requests(void)
{
    const dm_off_reason_t reasons[] = {DM_OFF_NO_PHONE, DM_OFF_BATTERY, DM_OFF_STUCK};
    for (size_t i = 0; i < sizeof(reasons) / sizeof(reasons[0]); i++) {
        rig_t r;
        rig_init(&r, true, AMBIENT);
        run(&r, TIMEOUT);
        CHECK_EQ(r.c.light, SC_DARK);
        r.power_off = reasons[i];
        run(&r, TICK);
        CHECK(r.c.turning_off);
        CHECK_EQ(r.c.light, SC_LIT);  // the turning-off screen shows
        CHECK_EQ(r.cur.off_reason, reasons[i]);
        // Nothing changes it from here: buttons, events, the timeout.
        r.power_off = DM_OFF_NONE;
        boot_press(&r);
        next_press(&r);
        r.cur.bonds = 3;
        run(&r, 2 * TIMEOUT);
        CHECK(r.c.turning_off);
        CHECK_EQ(r.c.light, SC_LIT);
        CHECK_EQ(r.c.off_reason, reasons[i]);
    }
}

void test_external_power(void)
{
    rig_t r;
    // Dark on battery, plugged in: ambient.
    rig_init(&r, true, AMBIENT);
    run(&r, TIMEOUT);
    CHECK_EQ(r.c.light, SC_DARK);
    r.cur.on_external_power = true;
    run(&r, TICK);
    CHECK_EQ(r.c.light, SC_AMBIENT);
    // Unplugged: dark (with the heartbeat).
    r.cur.on_external_power = false;
    run(&r, TICK);
    CHECK_EQ(r.c.light, SC_DARK);
    // Plugged in with ambient step 0: stays dark.
    rig_init(&r, true, 0);
    run(&r, TIMEOUT);
    r.cur.on_external_power = true;
    run(&r, TICK);
    CHECK_EQ(r.c.light, SC_DARK);
    // Lit: plugging in changes nothing until the timeout.
    rig_init(&r, true, AMBIENT);
    r.cur.on_external_power = true;
    run(&r, TICK);
    CHECK_EQ(r.c.light, SC_LIT);
}
