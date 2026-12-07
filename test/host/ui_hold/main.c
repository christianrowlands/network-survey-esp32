// Host tests for the button press timestamps (ui_hold.h): a press is never
// stored as "released", and the held time is right at boot, past the 24.8-day
// point where a signed 32-bit start went negative, and across the 49.7-day
// wrap of the 32-bit millisecond count.

#include <stdio.h>

#include "ui_hold.h"

static int s_failures;
static int s_checks;

#define CHECK(cond)                                                                  \
    do {                                                                             \
        s_checks++;                                                                  \
        if (!(cond)) {                                                               \
            s_failures++;                                                            \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                            \
    } while (0)

#define CHECK_EQ(a, b) CHECK((long long)(a) == (long long)(b))

#define DAY_MS (24LL * 60 * 60 * 1000)
#define WRAP_MS (1LL << 32)

static void test_stamp(void)
{
    CHECK_EQ(ui_hold_stamp(0), 1);  // 0 means released
    CHECK_EQ(ui_hold_stamp(1), 1);
    CHECK_EQ(ui_hold_stamp(1234), 1234);
    CHECK_EQ(ui_hold_stamp(WRAP_MS), 1);  // lands on 0 after the wrap
    CHECK_EQ(ui_hold_stamp(WRAP_MS + 5), 5);
    CHECK(ui_hold_stamp((1LL << 31) + 7) == 0x80000007u);
}

// A press at t held for d ms reads as d, wherever t falls.
static void check_held(long long t, uint32_t d)
{
    uint32_t stamp = ui_hold_stamp(t);
    uint32_t expect = (uint32_t)t == 0 ? (d > 0 ? d - 1 : 0) : d;  // stamp 1 for 0
    CHECK_EQ(ui_hold_elapsed(stamp, t + d), expect);
}

static void test_elapsed(void)
{
    const long long starts[] = {
        1,
        20,
        DAY_MS,
        (1LL << 31) - 1,       // just before a signed start went negative
        (1LL << 31),           // 24.8 days
        (1LL << 31) + 20,
        25 * DAY_MS,
        WRAP_MS - 2000,        // a hold that spans the wrap
        WRAP_MS - 1,
        WRAP_MS,
        WRAP_MS + 1,
        60 * DAY_MS,
        3 * WRAP_MS + 12345,
    };
    const uint32_t holds[] = {0, 20, 499, 500, 2999, 3000, 10000, 60000};
    for (size_t i = 0; i < sizeof(starts) / sizeof(starts[0]); i++) {
        for (size_t j = 0; j < sizeof(holds) / sizeof(holds[0]); j++) {
            check_held(starts[i], holds[j]);
        }
    }
    // The reviewer's case: a press after 24.8 days of uptime is not a 3 s hold
    // on the first look.
    long long t = 25 * DAY_MS;
    CHECK(ui_hold_elapsed(ui_hold_stamp(t), t + 20) < 3000);
    // A clock sample from before the press reads as just pressed.
    CHECK_EQ(ui_hold_elapsed(ui_hold_stamp(t), t - 5), 0);
    CHECK_EQ(ui_hold_elapsed(ui_hold_stamp(WRAP_MS + 3), WRAP_MS - 3), 0);
}

int main(void)
{
    test_stamp();
    test_elapsed();
    if (s_failures) {
        fprintf(stderr, "ui_hold: %d of %d checks failed\n", s_failures, s_checks);
        return 1;
    }
    printf("ui_hold: OK (%d checks)\n", s_checks);
    return 0;
}
