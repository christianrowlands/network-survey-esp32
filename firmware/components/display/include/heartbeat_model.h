// Heartbeat flash while the screen is dark on battery: which color, single
// or double, and how often, for the board's state. Pure logic with no ESP-IDF
// or LVGL calls, so the host tests in test/host/heartbeat can run it.
//
// The backlight lights the whole panel, so a lit dot costs as much as a lit
// screen. A short flash every few seconds is the cheapest way to show that the
// Scout is on and what it is doing.
#pragma once

#include <stdbool.h>
#include <stdint.h>

// Flash timing (display_heartbeat.c). The panel needs 5 ms after sleep out
// before it takes commands, plus about one frame to show the dot.
#define HB_SETTLE_MS 25
#define HB_ON_MS 100
#define HB_GAP_MS 150  // between the two flashes of a double

// Colors, 0xRRGGBB, matching the status tones of the full screen.
#define HB_RGB_ERROR 0xF87171u
#define HB_RGB_AWAY 0xFBBF24u
#define HB_RGB_SURVEY 0x22C55Eu
#define HB_RGB_OTA 0xE879F9u
#define HB_RGB_CONNECTED 0x3B82F6u
#define HB_RGB_NO_PHONE 0xE6EDF3u  // white: gray reads as off at low brightness

typedef struct {
    bool error;                     // the error LED state is set
    bool surveying;
    bool phone_away;                // surveying with no phone (orphan countdown running)
    bool ota_no_phone;              // an update is running and no phone is connected
    bool connected;                 // at least one phone connected
    bool battery_low;               // on battery and at or below the low battery level
    bool on_external_power;         // USB: the screen is dimmed instead, never flashes
    bool pairing_or_ota_screen_on;  // the full screen is on, so no flash
} hb_input_t;

typedef struct {
    bool flash;          // false: stay dark
    uint32_t rgb;        // dot color, 0xRRGGBB
    bool twice;          // a double flash: on, HB_GAP_MS off, on
    uint32_t period_ms;  // from the start of one flash to the start of the next
} hb_pattern_t;

// The pattern for this state. The first matching row wins:
//   error                      red      double  active period
//   surveying, phone away      amber    double  active period
//   surveying                  green    single  active period
//   update with no phone       magenta  single  active period
//   connected                  blue     single  idle period
//   anything else              white    single  idle period
// battery_low turns the color red and keeps the rhythm. No flash on external
// power, while the pairing or update screen is on, or when
// CONFIG_NS_DISPLAY_HEARTBEAT is off. The periods are
// CONFIG_NS_DISPLAY_HEARTBEAT_ACTIVE_S and CONFIG_NS_DISPLAY_HEARTBEAT_IDLE_S.
hb_pattern_t hb_pattern_for(const hb_input_t *in);

// How long the panel is awake (sleep out to sleep in) for one flash of this
// pattern, 0 when it does not flash. The ST7789 needs 120 ms between sleep
// out and sleep in, so this is never less than that.
uint32_t hb_awake_ms(const hb_pattern_t *p);

// True when the next flash is due: period_ms has passed since the later of
// last_ms (the start of the last flash, 0 if none) and dark_since_ms (when
// the screen went dark). So the first flash comes one period after the screen
// goes dark, and a flash from an earlier dark spell does not count.
bool hb_due(const hb_pattern_t *p, uint64_t now_ms, uint64_t last_ms, uint64_t dark_since_ms);
