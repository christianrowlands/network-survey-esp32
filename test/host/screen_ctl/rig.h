// The screen controller's test rig, shared by the screen_ctl test files:
// check macros and the display task loop in miniature (rig.c).
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "screen_ctl.h"

extern int g_failures;
extern int g_checks;

#define CHECK(cond)                                                                  \
    do {                                                                             \
        g_checks++;                                                                  \
        if (!(cond)) {                                                               \
            g_failures++;                                                            \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                            \
    } while (0)

#define CHECK_EQ(a, b) CHECK((long long)(a) == (long long)(b))

#define TIMEOUT 20000u
#define AMBIENT 2
#define OFF_HOLD 3000u
#define CONFIRM 10000u
#define TICK 200u

// The task loop in miniature: events, then a sample, then a tick.
typedef struct {
    screen_ctl_t c;
    dm_input_t prev, cur;
    uint64_t now;
    bool next_held;
    uint64_t next_since;
    uint32_t auto_off_left_ms;
    dm_off_reason_t power_off;
} rig_t;

// An idle board on battery, bonded, nothing connected.
dm_input_t idle_input(void);
void rig_init(rig_t *r, bool can_power_off, uint8_t ambient);
// One display tick at the current time.
void tick(rig_t *r);
// Advances time in display ticks.
void run(rig_t *r, uint32_t ms);
// One button event; IO0 down and up also track the hold.
void ev(rig_t *r, sc_event_t e);
// A short IO0 press (NEXT) and a BOOT press.
void next_press(rig_t *r);
void boot_press(rig_t *r);
// An IO0 hold for ms, let go (no NEXT: longer than a press).
void next_hold(rig_t *r, uint32_t ms);

// The tests, by file.
void test_start_and_timeout(void);  // test_buttons.c
void test_dimming_resets_page_and_toast(void);
void test_paging(void);
void test_wake_press_is_consumed(void);
void test_boot_seen_by_sample_first(void);
void test_boot_screen_off(void);
void test_boot_ignored(void);
void test_next_ignored(void);
void test_off_hold(void);  // test_power.c
void test_confirm(void);
void test_auto_off_warning(void);
void test_power_off_requests(void);
void test_external_power(void);
