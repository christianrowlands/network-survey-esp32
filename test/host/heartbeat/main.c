// Host tests for the heartbeat flash: the color, rhythm and period for each
// board state, when it stays dark, how long the panel is awake, and when the
// next flash is due. Built twice by the Makefile: with the heartbeat on
// (CONFIG_NS_DISPLAY_HEARTBEAT=1, an opt-in) and with -DHB_TEST_DISABLED, where
// it must never flash.

#include <stdio.h>
#include <string.h>

#include "heartbeat_model.h"

static int s_failures;
static int s_checks;

#define CHECK(cond)                                                                    \
    do {                                                                               \
        s_checks++;                                                                    \
        if (!(cond)) {                                                                 \
            s_failures++;                                                              \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                              \
    } while (0)

#define CHECK_EQ(a, b) CHECK((long long)(a) == (long long)(b))

// The Makefile sets the periods to 5 s and 10 s, the Kconfig defaults.
#define ACTIVE 5000
#define IDLE 10000

static hb_input_t none(void)
{
    hb_input_t in;
    memset(&in, 0, sizeof(in));
    return in;
}

static void check_pattern(const hb_input_t *in, uint32_t rgb, bool twice, uint32_t period, int line)
{
    hb_pattern_t p = hb_pattern_for(in);
    int before = s_failures;
    CHECK(p.flash);
    CHECK_EQ(p.rgb, rgb);
    CHECK_EQ(p.twice, twice);
    CHECK_EQ(p.period_ms, period);
    if (s_failures != before) {
        fprintf(stderr, "  (pattern checked from line %d)\n", line);
    }
}

#define PATTERN(in, rgb, twice, period) check_pattern(&(in), (rgb), (twice), (period), __LINE__)

#ifndef HB_TEST_DISABLED

static void test_each_state(void)
{
    hb_input_t in = none();
    PATTERN(in, HB_RGB_NO_PHONE, false, IDLE);

    in = none();
    in.connected = true;
    PATTERN(in, HB_RGB_CONNECTED, false, IDLE);

    in = none();
    in.ota_no_phone = true;
    PATTERN(in, HB_RGB_OTA, false, ACTIVE);

    in = none();
    in.surveying = true;
    in.connected = true;
    PATTERN(in, HB_RGB_SURVEY, false, ACTIVE);

    in = none();
    in.surveying = true;
    in.phone_away = true;
    PATTERN(in, HB_RGB_AWAY, true, ACTIVE);

    in = none();
    in.error = true;
    PATTERN(in, HB_RGB_ERROR, true, ACTIVE);
}

static void test_first_match_wins(void)
{
    // Error beats everything else.
    hb_input_t in = none();
    in.error = true;
    in.surveying = true;
    in.phone_away = true;
    in.ota_no_phone = true;
    in.connected = true;
    PATTERN(in, HB_RGB_ERROR, true, ACTIVE);

    // Phone away only counts while surveying.
    in = none();
    in.phone_away = true;
    PATTERN(in, HB_RGB_NO_PHONE, false, IDLE);
    in.connected = true;
    PATTERN(in, HB_RGB_CONNECTED, false, IDLE);

    // Surveying beats an update and a connection.
    in = none();
    in.surveying = true;
    in.ota_no_phone = true;
    in.connected = true;
    PATTERN(in, HB_RGB_SURVEY, false, ACTIVE);

    // An update with no phone beats a stale connected flag.
    in = none();
    in.ota_no_phone = true;
    in.connected = true;
    PATTERN(in, HB_RGB_OTA, false, ACTIVE);
}

static void test_battery_low(void)
{
    // Red, with each state's rhythm and period kept.
    hb_input_t in = none();
    in.battery_low = true;
    PATTERN(in, HB_RGB_ERROR, false, IDLE);

    in.connected = true;
    PATTERN(in, HB_RGB_ERROR, false, IDLE);

    in = none();
    in.battery_low = true;
    in.surveying = true;
    PATTERN(in, HB_RGB_ERROR, false, ACTIVE);

    in.phone_away = true;
    PATTERN(in, HB_RGB_ERROR, true, ACTIVE);

    in = none();
    in.battery_low = true;
    in.ota_no_phone = true;
    PATTERN(in, HB_RGB_ERROR, false, ACTIVE);
}

static void test_stays_dark(void)
{
    hb_input_t states[6];
    for (int i = 0; i < 6; i++) {
        states[i] = none();
    }
    states[1].connected = true;
    states[2].ota_no_phone = true;
    states[3].surveying = true;
    states[4].surveying = true;
    states[4].phone_away = true;
    states[5].error = true;
    states[5].battery_low = true;

    for (int i = 0; i < 6; i++) {
        hb_input_t in = states[i];
        in.on_external_power = true;
        hb_pattern_t p = hb_pattern_for(&in);
        CHECK(!p.flash);
        CHECK_EQ(hb_awake_ms(&p), 0);

        in = states[i];
        in.pairing_or_ota_screen_on = true;
        p = hb_pattern_for(&in);
        CHECK(!p.flash);
    }
}

#endif  // HB_TEST_DISABLED

static void test_disabled(void)
{
    // Built without CONFIG_NS_DISPLAY_HEARTBEAT: never flashes.
    hb_input_t in = none();
    hb_pattern_t p = hb_pattern_for(&in);
    CHECK(!p.flash);
    in.error = true;
    in.battery_low = true;
    p = hb_pattern_for(&in);
    CHECK(!p.flash);
    in = none();
    in.surveying = true;
    p = hb_pattern_for(&in);
    CHECK(!p.flash);
    CHECK(!hb_due(&p, 1000000, 0, 0));
}

static void test_awake_ms(void)
{
    hb_pattern_t p = {.flash = true, .rgb = HB_RGB_SURVEY, .twice = false, .period_ms = ACTIVE};
    // 25 ms settle + 100 ms on, which also meets the 120 ms sleep out to
    // sleep in rule.
    CHECK_EQ(hb_awake_ms(&p), 125);
    CHECK(hb_awake_ms(&p) >= 120);
    p.twice = true;
    CHECK_EQ(hb_awake_ms(&p), 375);  // 25 + 100 on + 150 off + 100 on
    p.flash = false;
    CHECK_EQ(hb_awake_ms(&p), 0);
}

static void test_due(void)
{
    hb_pattern_t p = {.flash = true, .rgb = HB_RGB_CONNECTED, .period_ms = IDLE};
    uint64_t dark = 50000;

    // The first flash comes one period after the screen goes dark.
    CHECK(!hb_due(&p, dark, 0, dark));
    CHECK(!hb_due(&p, dark + IDLE - 1, 0, dark));
    CHECK(hb_due(&p, dark + IDLE, 0, dark));

    // Then one period after the start of the last flash.
    uint64_t last = dark + IDLE + 3;
    CHECK(!hb_due(&p, last + IDLE - 1, last, dark));
    CHECK(hb_due(&p, last + IDLE, last, dark));
    CHECK(hb_due(&p, last + 5 * IDLE, last, dark));  // late ticks still flash

    // A flash from an earlier dark spell does not make the next one early.
    uint64_t dark2 = last + 100;
    CHECK(!hb_due(&p, dark2 + 1, last, dark2));
    CHECK(!hb_due(&p, dark2 + IDLE - 1, last, dark2));
    CHECK(hb_due(&p, dark2 + IDLE, last, dark2));

    // A period change (a new state) applies to the next flash.
    p.period_ms = ACTIVE;
    CHECK(hb_due(&p, last + ACTIVE, last, dark));

    // No flash: never due.
    p.flash = false;
    CHECK(!hb_due(&p, last + 10 * IDLE, last, dark));
    p.flash = true;
    p.period_ms = 0;
    CHECK(!hb_due(&p, last + 10 * IDLE, last, dark));
}

int main(void)
{
#ifndef HB_TEST_DISABLED
    const char *name = "heartbeat";
    test_each_state();
    test_first_match_wins();
    test_battery_low();
    test_stays_dark();
#else
    const char *name = "heartbeat (disabled)";
    test_disabled();
#endif
    (void)test_disabled;
    (void)check_pattern;
    test_awake_ms();
    test_due();
    if (s_failures) {
        printf("%s: %d of %d checks FAILED\n", name, s_failures, s_checks);
        return 1;
    }
    printf("%s: OK (%d checks)\n", name, s_checks);
    return 0;
}
