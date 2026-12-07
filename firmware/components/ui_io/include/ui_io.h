// Status LED patterns, BOOT button events and an optional second button
// (boards with a screen use it to page through the screen).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

// LED modes in rising priority. Several can be active at once; the LED shows
// the highest active one. IDLE is always active.
typedef enum {
    UI_LED_IDLE = 0,
    UI_LED_CONNECTED,
    UI_LED_SURVEYING,
    UI_LED_PAIRING,
    UI_LED_OTA,
    UI_LED_ERROR,
    UI_LED_CONFIRM,  // short acknowledgement, shown with ui_io_led_pulse
    UI_LED_MODE_COUNT,
} ui_led_mode_t;

typedef enum {
    UI_BUTTON_SHORT_PRESS,       // released before 3 s
    UI_BUTTON_HOLD_3S,           // still held after 3 s (fires once per press)
    UI_BUTTON_HOLD_10S_AT_BOOT,  // pressed in the first 5 s after boot and held 10 s
    UI_BUTTON_PRESSED,           // BOOT went down (before any of the above)
    // The second button (T-Display C5: IO0, also the power button). A press
    // that was already down when ui_io started (the hold that turned the
    // board on) sends none of these; see ui_io_next_power_on_hold.
    UI_BUTTON_NEXT,              // released before 500 ms: a press, not a hold
    UI_BUTTON_NEXT_PRESSED,      // went down
    UI_BUTTON_NEXT_RELEASED,     // released after any duration (after NEXT for a press)
} ui_button_event_t;

// Called from the ui_io task. Keep it short; post work elsewhere if needed.
typedef void (*ui_button_cb_t)(ui_button_event_t event, void *ctx);

esp_err_t ui_io_init(ui_button_cb_t button_cb, void *ctx);

void ui_io_led_set(ui_led_mode_t mode, bool active);

// Shows mode for duration_ms, then clears it.
void ui_io_led_pulse(ui_led_mode_t mode, uint32_t duration_ms);

const char *ui_button_event_name(ui_button_event_t event);

// Active LED modes, bit per ui_led_mode_t (IDLE always set). Any task.
uint32_t ui_io_led_mask(void);

// True while BOOT is held: how long, and whether the press began in the first
// 5 s after boot (where a 10 s hold deletes every bond). Any task.
bool ui_io_boot_hold(uint32_t *held_ms, bool *at_boot);

// True while the second button is held: how long (held_ms may be NULL). False
// for a press that began before ui_io started. Any task.
bool ui_io_next_hold(uint32_t *held_ms);

// True while the second button is still held from before ui_io started: on a
// board with soft-off, the hold that turned it on ("You can let go"). It ends
// at the first release and never comes back. Any task.
bool ui_io_next_power_on_hold(void);
