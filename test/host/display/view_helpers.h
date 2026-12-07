// Helpers shared by the display host test files (view_helpers.c).
#pragma once

#include <stdbool.h>

#include "display_model.h"
#include "scenarios.h"

// The text exactly equal to text, or NULL.
const dm_text_t *find(const dm_view_t *v, const char *text);
bool has(const dm_view_t *v, const char *text);
bool has_prefix(const dm_view_t *v, const char *prefix);

// dm_build, checking that every label fits its font.
dm_view_t build(const dm_input_t *in, dm_page_t page);

// The scenario with this id (the first one, with a message, when none).
const scenario_t *scenario(const char *id);
dm_view_t build_id(const char *id);
