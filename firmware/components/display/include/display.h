// Status screen for boards that have one (CONFIG_NS_BOARD_HAS_DISPLAY). A
// button press lights it, and so do the events a user is waiting for (pairing
// window, new bond, bonds erased, firmware update, an error, low battery).
// After CONFIG_NS_DISPLAY_TIMEOUT_S it goes dark on battery, with a short
// heartbeat flash of the state's color, or dims on USB power; an update with
// a phone, an open pairing window or a held button keep it lit. The display
// task also runs the power button (IO0 hold to turn off, with soft-off) and
// the automatic off. Without a screen every call does nothing.
#pragma once

#include "esp_err.h"
#include "ns_board.pb.h"
#include "power.h"
#include "sdkconfig.h"
#include "ui_io.h"

#if CONFIG_NS_BOARD_HAS_DISPLAY

// Brings up the panel and LVGL with the screen still dark. Call first thing
// at boot, before the radios break up internal RAM: each of the two draw
// buffers needs 13.6 KB of contiguous internal DMA memory. display_init uses
// what this set up, or tries again if it failed.
esp_err_t display_early_init(void);

// Starts the screen task. Call after the other modules are initialized.
esp_err_t display_init(void);

// The screen during the wake check after soft-off (power_wake_feedback_t,
// for power_boot_check): lights it while the power button is held, and after
// a press too short shows how to turn on.
void display_wake_feedback(power_wake_step_t step);

// Button events, from the ui_io task.
void display_on_button(ui_button_event_t event);

// Counts distinct access points, clients and BLE devices for the screen.
// Called for every record, from any task.
void display_on_record(const ns_board_v1_Record *rec);

// A survey started: the counts start again from zero.
void display_survey_started(void);

#else

static inline esp_err_t display_early_init(void)
{
    return ESP_OK;
}

static inline esp_err_t display_init(void)
{
    return ESP_OK;
}
static inline void display_wake_feedback(power_wake_step_t step)
{
    (void)step;
}
static inline void display_on_button(ui_button_event_t event)
{
    (void)event;
}
static inline void display_on_record(const ns_board_v1_Record *rec)
{
    (void)rec;
}
static inline void display_survey_started(void)
{
}

#endif
