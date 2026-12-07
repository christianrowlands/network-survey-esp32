// Measures labels with the Montserrat metrics in font_metrics.h, the way
// LVGL does, and checks a whole view: every text inside its area, no two
// texts overlapping, only glyphs the fonts have.
#pragma once

#include "display_model.h"

// Width in px of text at font, or -1 if it has a character the font lacks.
int fit_width(dm_font_t font, const char *text);

// The line height of font in the real font data.
int fit_line_height(dm_font_t font);

// Checks view; prints each problem with where. Returns the problem count.
int fit_check(const dm_view_t *view, const char *where);
