// Shared by the display_model*.c files: a small builder that appends texts,
// boxes and bars to a dm_view_t, and the screen builders of each file. Not
// part of the component's API. Pure, like the model.
#pragma once

#include <stdarg.h>

#include "display_model.h"

// Screen geometry (portrait, 170 x 320) and the layout grid.
#define DM_W 170
#define DM_H 320
#define DM_LEFT 8     // content runs x 8 to 162
#define DM_RIGHT 162
#define DM_PANEL_LEFT 18  // inside an overlay panel
#define DM_PANEL_RIGHT 152
#define DM_PANEL_BOTTOM 268

#define PAIR_WINDOW_MS 60000u

// Line height of each dm_font_t (lv_font_montserrat_*.line_height; the host
// test checks these against the fonts).
extern const int16_t DM_LINE_H[DM_FONT_COUNT];

typedef struct {
    dm_view_t *v;
    const dm_input_t *in;
    uint8_t group;  // what the next item belongs to
} dmb_t;

// Starts a new body group: everything added until the next call is hidden
// together when an overlay panel covers any part of it.
void dmb_group(dmb_t *b);

dm_text_t *dmb_text(dmb_t *b, dm_font_t font, uint32_t rgb, dm_align_t align, int x, int y, const char *fmt, ...)
    __attribute__((format(printf, 7, 8)));
dm_box_t *dmb_box(dmb_t *b, int x, int y, int w, int h, uint32_t rgb);
dm_bar_t *dmb_bar(dmb_t *b, int x, int y, int w, int h, uint32_t rgb, int permille);

// 1 px divider across the content width.
void dmb_rule(dmb_t *b, int y);
// Label (14 pt muted) on the left, value (20 pt) right-aligned, in one group.
dm_text_t *dmb_row(dmb_t *b, int y, const char *label, const char *value);
// The 28 pt NS-XXXX name, centered, in its own group.
void dmb_name(dmb_t *b, int y);

// num / den in permille, 0 to 1000.
int dm_permille(uint64_t num, uint64_t den);

// Status page screens (display_model_status.c).
void dm_build_starting(dmb_t *b);
void dm_build_pairing(dmb_t *b);
void dm_build_idle(dmb_t *b);
void dm_build_surveying(dmb_t *b);
void dm_build_updating(dmb_t *b);
void dm_build_error(dmb_t *b);

// Survey and This Scout pages (display_model_pages.c).
void dm_build_survey_page(dmb_t *b);
void dm_build_scout_page(dmb_t *b);

// Power screens and overlay panels (display_model_power.c).
void dm_build_confirm_off(dmb_t *b);
void dm_build_turning_off(dmb_t *b);
// Adds the overlay panel that applies, if any, hiding what it covers.
void dm_build_panel(dmb_t *b);

// Chrome (display_model.c).
void dm_status_bar(dmb_t *b);
void dm_band(dmb_t *b, dm_tone_t tone, const char *word, const char *index);
