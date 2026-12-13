// Wrap-safe sequence comparison for the LCD flush counters (display_lcd.c).
// Pure, so the host tests can check it.
#pragma once

#include <stdbool.h>
#include <stdint.h>

// True when a is behind b, also across the 32-bit wrap (as long as the two
// are under 2^31 apart, which chunk counts always are).
static inline bool display_seq_before(uint32_t a, uint32_t b)
{
    return (int32_t)(a - b) < 0;
}
