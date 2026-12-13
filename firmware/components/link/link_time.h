// Which source set the board clock, and when a GPS fix may set it (docs/
// protocol.md section 6, "SetTime"). The phone's SetTime always sets the
// clock. With no SetTime since boot, the first valid GPS fix sets it once;
// later fixes never move it, so record times never jitter with GPS latency.
//
// Pure C, host tested in test/host/link_stream.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Times outside 2001 to 2100 are not a real clock (SetTime answers
// INVALID_ARGUMENT for them).
#define LINK_UNIX_MS_MIN 1000000000000ULL
#define LINK_UNIX_MS_MAX 4102444800000ULL

typedef enum {
    LINK_CLOCK_NONE,   // milliseconds since boot
    LINK_CLOCK_GPS,    // set once from a GPS fix
    LINK_CLOCK_PHONE,  // set by SetTime
} link_clock_source_t;

static inline bool link_unix_ms_valid(uint64_t unix_ms)
{
    return unix_ms >= LINK_UNIX_MS_MIN && unix_ms <= LINK_UNIX_MS_MAX;
}

// A GpsFix may set the clock: nothing has set it yet, the fix is a real one
// (NMEA GGA quality 1 to 5; 6 is dead reckoning) and its UTC time is known
// and plausible.
bool link_clock_accept_gps(link_clock_source_t source, uint32_t fix_quality, uint64_t fix_time_ms);

#ifdef __cplusplus
}
#endif
