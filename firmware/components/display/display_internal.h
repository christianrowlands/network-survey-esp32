// Shared between the files of the display component. Not part of its API.
//   display.c            task: events, lit / ambient / dark, heartbeat, turning off
//   screen_ctl.c         button map and power-off flow (pure)
//   display_power.c      power policy glue: USB, time left, automatic off, current log
//   display_sample.c     state snapshot, distinct-address counters, histories
//   display_lcd.c        ST7789 panel, backlight, LVGL display driver
//   display_heartbeat.c  heartbeat flash while the screen is dark
//   display_view.c       LVGL objects for dm_view_t
//   display_model*.c, display_format.c, display_stats.c, heartbeat_model.c,
//   heard.c              pure logic, host tested
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "display_model.h"
#include "esp_err.h"

#define DISPLAY_W 170
#define DISPLAY_H 320

// Brings up SPI, the panel (asleep, backlight off) and LVGL. Once: later
// calls return ESP_OK (the wake screen may have brought it up already).
esp_err_t display_lcd_init(void);

// Draws the active LVGL screen in full now, wakes the panel and lights the
// backlight. For the wake screen, before the display task runs.
void display_lcd_show_now(void);

// Puts the display's own screen back in place of the wake screen
// (display_wake.c), before display_view_init takes the active screen.
void display_wake_done(void);

// Panel sleep for the screen going on or off. Waking takes about 100 ms
// (sleep out and settle) and first puts the status screen back if the
// heartbeat frame was loaded (display_heartbeat_leave).
void display_lcd_panel_awake(bool awake);

// Backlight on at CONFIG_NS_DISPLAY_BRIGHTNESS, or off.
void display_lcd_backlight(bool on);

// AW9364 backlight step: 0 = off, 1 (dimmest) to 16 (full). Dimming steps
// down from the current step; brightening restarts from full (a 3 ms dark
// gap when already on).
void display_lcd_backlight_level(uint8_t step);
uint8_t display_lcd_backlight_step(void);  // the current step, 0 when off

// Raw sleep in (true) or out (false) without the IDF driver's 100 ms wait,
// for the heartbeat. Waits the ST7789's 5 ms after the command, and first
// holds off until 120 ms after the previous sleep in or out. No-op when the
// panel is already in that state.
void display_lcd_flash_sleep(bool sleep);

// Before deep sleep: backlight off, panel sleep in, then the backlight EN pin
// held low and the LCD reset pin held high through deep sleep.
// display_lcd_init releases the holds at the next boot.
void display_lcd_prepare_deep_sleep(void);

// Heartbeat flash (display_heartbeat.c). init: after display_lcd_init.
// prepare: with the backlight off, load the black frame with the dot in rgb
// (0xRRGGBB) and draw it into panel memory; a no-op if it is already there in
// that color. flash: one (or two) flashes of the prepared frame, blocking
// for hb_awake_ms(); skipped if nothing is prepared. leave: put the status
// screen back, fully invalidated (display_lcd_panel_awake(true) calls it).
void display_heartbeat_init(void);
void display_heartbeat_prepare(uint32_t rgb);
void display_heartbeat_flash(bool twice);
void display_heartbeat_leave(void);

// display_view_init and display_view_update are in display_view.h.

// Power policy (display_power.c). init: once, before the first update.
// button: any button event, which restarts the automatic-off idle time.
// update: after each display_sample (fresh: it read the gauge); fills in
// on_external_power, time_left_min, the 5 minute average battery_ma,
// auto_off_left_ms, last_off_reason and power_on_held, and returns why the
// board should turn itself off now (DM_OFF_NONE: it should not).
// log: CONFIG_NS_DISPLAY_LOG_CURRENT's 60 s average current, with the screen
// state (screen) and backlight step; does nothing when that is off.
void display_power_init(uint64_t now_ms);
void display_power_button(uint64_t now_ms);
dm_off_reason_t display_power_update(dm_input_t *in, bool fresh, uint64_t now_ms);
void display_power_log(const dm_input_t *in, const char *screen, uint64_t now_ms);
