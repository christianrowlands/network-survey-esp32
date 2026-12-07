// The board's state for the screen (display_sample.c): the distinct-address
// counters fed by display_on_record, the short histories behind the
// per-minute counts, sparkline and hop strip, and the last-survey summary.
// Not part of the component's API.
#pragma once

#include <stdbool.h>

#include "display_model.h"
#include "esp_err.h"

// Allocates the counters. Call once, before the screen task starts.
esp_err_t display_sample_init(void);

// Fills in from the modules' getters; prev is the previous sample. Call
// every tick, also while the screen is dark: the histories need it. The
// power-flow fields (dm_input_t "Power flow") and time_left_min are left
// for the caller (display_power.c and screen_ctl.c). Returns true when this
// call read the battery gauge (every 2 s with the screen on, 30 s dark), so
// the power policy can take each read once.
bool display_sample(dm_input_t *in, const dm_input_t *prev, bool screen_on);
