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
#include "sdkconfig.h"
#include "ui_io.h"

#if CONFIG_NS_BOARD_HAS_DISPLAY

// Starts the screen task. Call after the other modules are initialized.
esp_err_t display_init(void);

// Button events, from the ui_io task.
void display_on_button(ui_button_event_t event);

// Counts distinct access points, clients and BLE devices for the screen.
// Called for every record, from any task.
void display_on_record(const ns_board_v1_Record *rec);

// A survey started: the counts start again from zero.
void display_survey_started(void);

#else

static inline esp_err_t display_init(void)
{
    return ESP_OK;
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
