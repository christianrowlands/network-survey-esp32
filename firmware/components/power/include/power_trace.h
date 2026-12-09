// Power trace: a short trail of power events kept in NVS, so it survives a
// battery pull, and logged at the next boot. Diagnostic: it answers "did the
// board reach deep sleep, and when did it last run" after a board that would
// not turn back on.
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PT_BOOT = 1,       // a: reset reason, b: wake causes | off reason << 16 | bumps << 24
    PT_ALIVE,          // a: light | connections << 8 | state << 16 | external << 24, b: percent | mV << 8
    PT_WARN,           // the auto-off countdown began; a, b as PT_ALIVE
    PT_OFF_BEGIN,      // a: reason
    PT_OFF_PREPARED,   // power_shutdown_prepare returned; a: reason
    PT_SLEEP,          // about to start deep sleep; a: reason | stuck << 8 | button level << 9, b: ext1 error
} pt_stage_t;

// After NVS is up: logs the stored trail, then notes this boot.
void power_trace_boot(void);

// Notes one event (writes NVS). Not from an ISR.
void power_trace_note(pt_stage_t stage, uint32_t a, uint32_t b);

#ifdef __cplusplus
}
#endif
