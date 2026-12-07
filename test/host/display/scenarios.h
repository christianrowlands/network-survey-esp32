// Named board states, one per screen of the approved layout, shared by the
// host tests (text fit) and the render target (PNGs to compare with the
// reference renders). The ids match the reference file names.
#pragma once

#include "display_model.h"

typedef struct {
    const char *id;
    dm_page_t page;
    void (*fill)(dm_input_t *in);
} scenario_t;

extern const scenario_t SCENARIOS[];
extern const int SCENARIO_COUNT;

// A ready, paired Scout on battery with a GPS fix, 2 h 14 m after boot.
dm_input_t scenario_base(void);

// scenario_base() with the scenario applied.
dm_input_t scenario_input(const scenario_t *s);
