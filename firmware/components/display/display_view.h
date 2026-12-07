// Draws a dm_view_t with LVGL. No ESP-IDF includes, so the host render
// target (make -C test/host/display render) builds it as the firmware does.
#pragma once

#include "display_model.h"
#include "lvgl.h"

// Builds the objects on the active screen. Call once, after LVGL is up.
void display_view_init(void);

// Shows view: changes only what differs from the last call.
void display_view_update(const dm_view_t *view);

// The screen the view draws on, to load it again after another screen (the
// heartbeat frame) was shown.
lv_obj_t *display_view_screen(void);
