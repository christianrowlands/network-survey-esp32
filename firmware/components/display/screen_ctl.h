// Screen controller: what the two buttons do, when the screen is lit, dimmed
// (ambient, on USB) or dark, and the power-off flow (hold, confirm, turning
// off). Pure logic with no ESP-IDF or LVGL calls, so the host tests in
// test/host/screen_ctl can walk every row of the button map. display.c feeds
// it button events and a sample each tick and carries out what it decides:
// backlight levels, panel sleep, the heartbeat and the shutdown itself.
//
// A press that wakes a dark or dim screen is consumed: its release, and any
// hold after it, do nothing. The off hold counts only for an IO0 press that
// began on a lit screen (the pocket guard).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "display_model.h"

typedef enum {
    SC_LIT,      // full brightness
    SC_AMBIENT,  // on external power after the timeout: dimmed, status page
    SC_DARK,     // backlight off, panel asleep (with the optional heartbeat flash on battery)
} sc_light_t;

// The ui_io events the controller acts on.
typedef enum {
    SC_EV_NEXT_DOWN,   // IO0 went down (UI_BUTTON_NEXT_PRESSED)
    SC_EV_NEXT_PRESS,  // IO0 let go before 500 ms (UI_BUTTON_NEXT)
    SC_EV_NEXT_UP,     // IO0 let go after any time (UI_BUTTON_NEXT_RELEASED)
    SC_EV_BOOT_DOWN,   // BOOT went down (UI_BUTTON_PRESSED)
    SC_EV_BOOT_PRESS,  // BOOT let go before 3 s (UI_BUTTON_SHORT_PRESS)
} sc_event_t;

typedef struct {
    uint32_t timeout_ms;    // CONFIG_NS_DISPLAY_TIMEOUT_S, lit before it dims or goes dark
    uint8_t ambient_step;   // CONFIG_NS_DISPLAY_AMBIENT_BRIGHTNESS, 0: dark on USB too
    bool can_power_off;     // power_off_supported()
    uint32_t off_hold_ms;   // CONFIG_NS_POWER_OFF_HOLD_MS
    uint32_t confirm_ms;    // the "Turn off?" screen cancels itself after this
} sc_config_t;

// The world as of this tick.
typedef struct {
    const dm_input_t *prev, *cur;  // the last two samples
    bool next_held;                // ui_io_next_hold (never the power-on hold)
    uint32_t next_held_ms;
    uint32_t auto_off_left_ms;     // the automatic-off warning is up, 0 none
    dm_off_reason_t power_off;     // the policy turns it off now (no phone,
                                   // battery, stuck button), NONE otherwise
} sc_world_t;

typedef struct {
    sc_config_t cfg;
    sc_light_t light;
    dm_page_t page;
    dm_toast_t toast;
    uint64_t toast_until_ms;
    uint64_t active_ms;     // last button press or event: the timeout runs from here
    bool external;          // on external power, as of the last tick
    bool forced_dark;       // BOOT "Screen off" on USB: dark, not ambient, until
                            // the next button, event or replug
    bool auto_off_warning;  // the warning was up at the last tick

    // The IO0 press in progress.
    bool next_down;
    bool next_consumed;  // it does nothing more (it woke the screen, ...)
    bool boot_consumed;  // the BOOT press in progress does nothing more
    // The sample saw BOOT go down on a dark screen before its event arrived
    // (ui_io sets the held state, then queues the event): the screen is
    // already awake, and that event must count as the waking press.
    bool boot_wake_pending;

    uint32_t off_hold_ms;  // shown off hold, 0 none
    bool off_blocked;

    bool confirm;
    uint64_t confirm_until_ms;
    bool confirm_fresh;  // an IO0 press began after the confirm screen came up

    bool turning_off;
    dm_off_reason_t off_reason;
} screen_ctl_t;

// Starts lit on the Status page: the user just plugged the Scout in, reset it
// or turned it on.
void sc_init(screen_ctl_t *s, const sc_config_t *cfg, uint64_t now_ms);

// One button event. last is the latest sample (its state, pairing window and
// readiness decide what a press means).
void sc_event(screen_ctl_t *s, sc_event_t ev, const dm_input_t *last, uint64_t now_ms);

// Once per tick, after the sample: events that wake the screen, the timeout,
// external power coming and going, the off hold, the confirm timeout and a
// power-off asked for by the policy. Once turning_off is set it stays set and
// nothing else changes.
void sc_tick(screen_ctl_t *s, const sc_world_t *w, uint64_t now_ms);

// Copies what the model draws from the controller into in: the toast and
// the power-flow fields (off hold, confirm, turning off).
void sc_fill(const screen_ctl_t *s, dm_input_t *in, uint64_t now_ms);

// AW9364 step for the current light: full when lit, the ambient step when
// dimmed, 0 when dark.
uint8_t sc_backlight_step(const screen_ctl_t *s, uint8_t full_step);

// The confirm screen applies: turning off now would lose records, because the
// survey runs with the phone away and some of it is not sent yet.
bool sc_data_at_risk(const dm_input_t *in);
