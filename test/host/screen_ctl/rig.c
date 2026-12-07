// The screen controller's test rig (rig.h): events, then a sample, then a
// tick, as display.c runs them.

#include "rig.h"

#include <string.h>

int g_failures;
int g_checks;

dm_input_t idle_input(void)
{
    dm_input_t in;
    memset(&in, 0, sizeof(in));
    in.ready = true;
    in.bonds = 1;
    in.has_battery = true;
    in.battery_percent = 80;
    in.time_left_min = -1;
    in.can_power_off = true;
    return in;
}

void rig_init(rig_t *r, bool can_power_off, uint8_t ambient)
{
    memset(r, 0, sizeof(*r));
    r->now = 1000;
    sc_config_t cfg = {
        .timeout_ms = TIMEOUT,
        .ambient_step = ambient,
        .can_power_off = can_power_off,
        .off_hold_ms = OFF_HOLD,
        .confirm_ms = CONFIRM,
    };
    sc_init(&r->c, &cfg, r->now);
    r->prev = idle_input();
    r->cur = idle_input();
}

void tick(rig_t *r)
{
    sc_world_t w = {
        .prev = &r->prev,
        .cur = &r->cur,
        .next_held = r->next_held,
        .next_held_ms = r->next_held ? (uint32_t)(r->now - r->next_since) : 0,
        .auto_off_left_ms = r->auto_off_left_ms,
        .power_off = r->power_off,
    };
    sc_tick(&r->c, &w, r->now);
    sc_fill(&r->c, &r->cur, r->now);
    r->prev = r->cur;
}

void run(rig_t *r, uint32_t ms)
{
    for (uint32_t t = 0; t < ms; t += TICK) {
        r->now += TICK;
        tick(r);
    }
}

void ev(rig_t *r, sc_event_t e)
{
    if (e == SC_EV_NEXT_DOWN) {
        r->next_held = true;
        r->next_since = r->now;
    } else if (e == SC_EV_NEXT_UP) {
        r->next_held = false;
    }
    sc_event(&r->c, e, &r->prev, r->now);
}

void next_press(rig_t *r)
{
    ev(r, SC_EV_NEXT_DOWN);
    run(r, TICK);
    ev(r, SC_EV_NEXT_PRESS);
    ev(r, SC_EV_NEXT_UP);
    run(r, TICK);
}

void boot_press(rig_t *r)
{
    ev(r, SC_EV_BOOT_DOWN);
    ev(r, SC_EV_BOOT_PRESS);
    run(r, TICK);
}

void next_hold(rig_t *r, uint32_t ms)
{
    ev(r, SC_EV_NEXT_DOWN);
    run(r, ms);
    if (!r->c.turning_off) {
        ev(r, SC_EV_NEXT_UP);
    }
}
