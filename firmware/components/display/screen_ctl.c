// Screen controller (see screen_ctl.h): the button map, the lit, ambient and
// dark states, and the power-off flow. Pure, like the model.

#include "screen_ctl.h"

#include <string.h>

void sc_init(screen_ctl_t *s, const sc_config_t *cfg, uint64_t now_ms)
{
    memset(s, 0, sizeof(*s));
    s->cfg = *cfg;
    s->light = SC_LIT;
    s->page = DM_PAGE_STATUS;
    s->active_ms = now_ms;
}

bool sc_data_at_risk(const dm_input_t *in)
{
    return in->state == DM_STATE_SURVEYING && in->orphan_left_ms > 0 && in->buffered_percent > 0;
}

// Lights the screen from dark or ambient. A screen that was not lit shows
// the Status page, whatever page was up before it went dark.
static void wake(screen_ctl_t *s, uint64_t now_ms)
{
    if (s->light != SC_LIT) {
        s->page = DM_PAGE_STATUS;
    }
    s->light = SC_LIT;
    s->forced_dark = false;
    s->active_ms = now_ms;
}

// The timeout, or BOOT's "Screen off": ambient on external power (unless
// "Screen off" asked for dark), dark otherwise. Either way back to the
// Status page with no toast, so a dimmed screen shows the state.
static void go_dark(screen_ctl_t *s)
{
    s->page = DM_PAGE_STATUS;
    s->toast = DM_TOAST_NONE;
    s->off_hold_ms = 0;
    s->off_blocked = false;
    bool ambient = s->external && s->cfg.ambient_step > 0 && !s->forced_dark;
    s->light = ambient ? SC_AMBIENT : SC_DARK;
}

static void start_off(screen_ctl_t *s, dm_off_reason_t reason)
{
    s->turning_off = true;
    s->off_reason = reason;
    s->confirm = false;
    s->off_hold_ms = 0;
    s->off_blocked = false;
    s->toast = DM_TOAST_NONE;
    s->light = SC_LIT;
}

static void on_next_down(screen_ctl_t *s, const dm_input_t *last, uint64_t now_ms)
{
    s->next_down = true;
    s->next_consumed = false;
    if (s->light != SC_LIT) {
        wake(s, now_ms);
        s->next_consumed = true;  // the pocket guard: a waking hold never turns it off
        return;
    }
    s->active_ms = now_ms;
    if (s->auto_off_warning) {
        s->next_consumed = true;  // it cancels the warning (display.c restarts the idle time)
    } else if (s->confirm) {
        s->confirm_fresh = true;  // a new press: its release turns off
    } else if (!last->ready) {
        s->next_consumed = true;  // starting: the buttons are not live yet
    }
}

static void on_next_press(screen_ctl_t *s, const dm_input_t *last, uint64_t now_ms)
{
    if (s->next_consumed || s->confirm || !last->ready || last->state == DM_STATE_OTA) {
        return;
    }
    s->page = dm_page_next(s->page, last->state == DM_STATE_SURVEYING);
    s->toast = DM_TOAST_NONE;
    s->active_ms = now_ms;
}

static void on_next_up(screen_ctl_t *s)
{
    if (s->confirm && s->confirm_fresh && !s->next_consumed) {
        start_off(s, DM_OFF_MANUAL);
    }
    s->next_down = false;
    s->next_consumed = false;
    s->off_hold_ms = 0;
    s->off_blocked = false;
}

static void on_boot_down(screen_ctl_t *s, uint64_t now_ms)
{
    if (s->boot_wake_pending) {
        // The sample saw this press first and already woke the screen with it.
        s->boot_wake_pending = false;
        s->boot_consumed = true;
        return;
    }
    s->boot_consumed = false;
    if (s->light != SC_LIT) {
        wake(s, now_ms);
        s->boot_consumed = true;
        return;
    }
    s->active_ms = now_ms;
    if (s->auto_off_warning) {
        s->boot_consumed = true;
    } else if (s->confirm) {
        s->confirm = false;  // Cancel
        s->boot_consumed = true;
    }
}

static void on_boot_press(screen_ctl_t *s, const dm_input_t *last)
{
    if (s->boot_consumed) {
        s->boot_consumed = false;
        return;
    }
    // Starting, an update or an open pairing window: the screen stays as it is.
    if (!last->ready || last->state == DM_STATE_OTA || last->window_left_ms > 0) {
        return;
    }
    s->forced_dark = s->external;  // on USB: fully dark rather than ambient
    go_dark(s);
}

void sc_event(screen_ctl_t *s, sc_event_t ev, const dm_input_t *last, uint64_t now_ms)
{
    if (s->turning_off) {
        return;
    }
    switch (ev) {
    case SC_EV_NEXT_DOWN:
        on_next_down(s, last, now_ms);
        break;
    case SC_EV_NEXT_PRESS:
        on_next_press(s, last, now_ms);
        break;
    case SC_EV_NEXT_UP:
        on_next_up(s);
        break;
    case SC_EV_BOOT_DOWN:
        on_boot_down(s, now_ms);
        break;
    case SC_EV_BOOT_PRESS:
        on_boot_press(s, last);
        break;
    }
}

// Plugging in or unplugging: a dark screen on battery dims up to ambient on
// USB, an ambient one goes dark on battery. Either ends "Screen off".
static void external_power(screen_ctl_t *s, bool external)
{
    if (external == s->external) {
        return;
    }
    s->external = external;
    s->forced_dark = false;
    if (!external && s->light == SC_AMBIENT) {
        s->light = SC_DARK;
    } else if (external && s->light == SC_DARK && s->cfg.ambient_step > 0) {
        s->light = SC_AMBIENT;
    }
}

// An event the user is waiting for (dm_should_wake): lights the screen and
// shows its toast. BOOT going down is one of them; it keeps the page when the
// screen is already lit, so "Screen off" does not flash the Status page first.
static void events(screen_ctl_t *s, const dm_input_t *prev, const dm_input_t *cur, uint64_t now_ms)
{
    if (!cur->boot_held) {
        s->boot_wake_pending = false;
    }
    if (!dm_should_wake(prev, cur)) {
        return;
    }
    bool boot_edge = cur->boot_held && !prev->boot_held;
    if (s->light != SC_LIT) {
        wake(s, now_ms);
        if (boot_edge) {
            // Seen here before its BOOT_DOWN event: that press only wakes.
            s->boot_wake_pending = true;
            s->boot_consumed = true;
        }
    } else if (!boot_edge) {
        s->page = DM_PAGE_STATUS;
    }
    s->forced_dark = false;
    s->active_ms = now_ms;
    dm_toast_t toast = dm_toast_for(prev, cur);
    if (toast != DM_TOAST_NONE) {
        s->toast = toast;
        s->toast_until_ms = now_ms + dm_toast_ms(toast);
    }
}

// The IO0 off hold, for a press that began on a lit screen. Returns true when
// it just turned the board off.
static bool off_hold(screen_ctl_t *s, const sc_world_t *w, uint64_t now_ms)
{
    const dm_input_t *cur = w->cur;
    s->off_hold_ms = 0;
    s->off_blocked = false;
    if (!w->next_held || !s->next_down || s->next_consumed || s->light != SC_LIT || s->confirm ||
        !s->cfg.can_power_off || !cur->ready) {
        return false;
    }
    if (w->next_held_ms < DM_HOLD_KEEP_ON_MS) {
        s->active_ms = now_ms;  // the screen stays on while the hold runs
    }
    s->off_hold_ms = w->next_held_ms;
    s->off_blocked = cur->state == DM_STATE_OTA;
    if (s->off_blocked || w->next_held_ms < s->cfg.off_hold_ms) {
        return false;
    }
    s->next_consumed = true;  // the rest of this hold does nothing
    s->off_hold_ms = 0;
    if (sc_data_at_risk(cur)) {
        s->confirm = true;
        s->confirm_fresh = false;
        s->confirm_until_ms = now_ms + s->cfg.confirm_ms;
        return false;
    }
    start_off(s, DM_OFF_MANUAL);
    return true;
}

void sc_tick(screen_ctl_t *s, const sc_world_t *w, uint64_t now_ms)
{
    const dm_input_t *cur = w->cur;
    external_power(s, cur->on_external_power);
    if (s->turning_off) {
        return;
    }
    if (w->power_off != DM_OFF_NONE) {
        start_off(s, w->power_off);
        return;
    }
    s->page = dm_page_valid(s->page, cur->state == DM_STATE_SURVEYING);
    events(s, w->prev, cur, now_ms);

    // The automatic-off warning wakes the screen once and keeps it on.
    if (w->auto_off_left_ms > 0) {
        if (!s->auto_off_warning) {
            wake(s, now_ms);
        }
        s->active_ms = now_ms;
    }
    s->auto_off_warning = w->auto_off_left_ms > 0;
    if (dm_keep_on(cur)) {
        s->active_ms = now_ms;
    }
    if (s->toast != DM_TOAST_NONE && now_ms >= s->toast_until_ms) {
        s->toast = DM_TOAST_NONE;
    }
    if (s->confirm) {
        s->active_ms = now_ms;
        if (now_ms >= s->confirm_until_ms) {
            s->confirm = false;  // nobody answered: keep surveying
        }
    }
    if (off_hold(s, w, now_ms)) {
        return;
    }
    if (s->light == SC_LIT && now_ms >= s->active_ms + s->cfg.timeout_ms) {
        go_dark(s);
    }
}

void sc_fill(const screen_ctl_t *s, dm_input_t *in, uint64_t now_ms)
{
    in->toast = s->light == SC_LIT ? s->toast : DM_TOAST_NONE;
    in->off_hold_ms = s->off_hold_ms;
    in->off_blocked = s->off_blocked;
    in->confirm_off = s->confirm;
    in->confirm_left_ms = s->confirm && s->confirm_until_ms > now_ms ? (uint32_t)(s->confirm_until_ms - now_ms) : 0;
    in->turning_off = s->turning_off;
    in->off_reason = s->turning_off ? s->off_reason : DM_OFF_NONE;
}

uint8_t sc_backlight_step(const screen_ctl_t *s, uint8_t full_step)
{
    switch (s->light) {
    case SC_LIT:
        return full_step;
    case SC_AMBIENT:
        return s->cfg.ambient_step;
    default:
        return 0;
    }
}
