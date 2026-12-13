// The orphan policy (link_orphan.h, protocol.md section 5), its hard limit
// for a record ring, and the power-off hold it reports.

#include "check.h"
#include "link_orphan.h"

#define R(name) ns_board_v1_StopReason_STOP_REASON_##name
#define MIN_MS (60 * 1000)
#define HOUR_MS (60 * MIN_MS)
#define MAX_S (4u * 3600u)  // the default hard limit, 4 h

static link_orphan_in_t away(int64_t oldest_ms)
{
    return (link_orphan_in_t){.surveying = true, .oldest_ms = oldest_ms};
}

// No acked delivery, or no location window: the 1.0 rule, 5 minutes.
static void test_timeout_rule(void)
{
    const link_orphan_phone_t phones[] = {{false, 0}, {false, 7200}, {true, 0}};
    for (int k = 0; k < 3; k++) {
        link_orphan_t o;
        link_orphan_init(&o);
        link_orphan_in_t in = away(-1);
        uint32_t left;
        CHECK(!link_orphan_acked_rule(&phones[k]));
        CHECK_EQ(link_orphan_step(&o, &phones[k], &in, 1000, MAX_S, &left), R(NONE));
        CHECK_EQ(left, 5 * MIN_MS);
        CHECK(!link_orphan_no_evict(&o, &phones[k]));  // 1.0: the ring overwrites
        CHECK_EQ(link_orphan_step(&o, &phones[k], &in, 1000 + 5 * MIN_MS - 1, MAX_S, &left), R(NONE));
        CHECK_EQ(left, 1);
        // Storage and age do not matter under this rule.
        in.storage_full = true;
        in.oldest_ms = 10 * HOUR_MS;
        CHECK_EQ(link_orphan_step(&o, &phones[k], &in, 1000 + 4 * MIN_MS, MAX_S, NULL), R(NONE));
        CHECK_EQ(link_orphan_step(&o, &phones[k], &in, 1000 + 5 * MIN_MS, MAX_S, &left), R(ORPHAN_TIMEOUT));
        CHECK(left == 0 && o.since_ms < 0);
    }
}

static void test_acked_rules(void)
{
    const link_orphan_phone_t ph = {.acked = true, .window_s = 7200};
    link_orphan_t o;
    uint32_t left;

    // Location window: the oldest stored record reaches 2 h.
    link_orphan_init(&o);
    link_orphan_in_t in = away(30 * MIN_MS);
    CHECK_EQ(link_orphan_step(&o, &ph, &in, 0, MAX_S, &left), R(NONE));
    CHECK_EQ(left, 90 * MIN_MS);  // sooner than the 4 h limit
    CHECK(link_orphan_no_evict(&o, &ph));
    in.oldest_ms = 2 * HOUR_MS - 1;
    CHECK_EQ(link_orphan_step(&o, &ph, &in, 90 * MIN_MS - 1, MAX_S, &left), R(NONE));
    in.oldest_ms = 2 * HOUR_MS;
    CHECK_EQ(link_orphan_step(&o, &ph, &in, 90 * MIN_MS, MAX_S, &left), R(LOCATION_WINDOW));
    CHECK(!link_orphan_no_evict(&o, &ph));

    // Nothing stored: the window counts from now; the limit is sooner here.
    link_orphan_init(&o);
    in = away(-1);
    link_orphan_step(&o, &ph, &in, 0, 3600, &left);
    CHECK_EQ(left, HOUR_MS);

    // A board with GPS skips the window and keeps going to the hard limit.
    link_orphan_init(&o);
    in = away(10 * HOUR_MS);
    in.gps = true;
    CHECK_EQ(link_orphan_step(&o, &ph, &in, 0, MAX_S, &left), R(NONE));
    CHECK_EQ(left, 4 * HOUR_MS);
    CHECK_EQ(link_orphan_step(&o, &ph, &in, 4 * HOUR_MS - 1, MAX_S, &left), R(NONE));
    CHECK_EQ(link_orphan_step(&o, &ph, &in, 4 * HOUR_MS, MAX_S, &left), R(ORPHAN_LIMIT));

    // A window longer than the hard limit: the limit wins.
    const link_orphan_phone_t far = {.acked = true, .window_s = 36000};
    link_orphan_init(&o);
    in = away(0);
    CHECK_EQ(link_orphan_step(&o, &far, &in, 0, MAX_S, &left), R(NONE));
    CHECK_EQ(left, 4 * HOUR_MS);
    in.oldest_ms = 4 * HOUR_MS;
    CHECK_EQ(link_orphan_step(&o, &far, &in, 4 * HOUR_MS, MAX_S, &left), R(ORPHAN_LIMIT));

    // Storage full first, whatever else.
    link_orphan_init(&o);
    in = away(0);
    link_orphan_step(&o, &ph, &in, 0, MAX_S, NULL);
    in.storage_full = true;
    CHECK_EQ(link_orphan_step(&o, &ph, &in, 1000, MAX_S, &left), R(STORAGE_FULL));
    CHECK_EQ(left, 0);

    // The phone comes back: the clock stops and starts again from the next
    // time it leaves.
    link_orphan_init(&o);
    in = away(0);
    link_orphan_step(&o, &ph, &in, 0, MAX_S, NULL);
    in.phone = true;
    CHECK_EQ(link_orphan_step(&o, &ph, &in, 3 * HOUR_MS, MAX_S, &left), R(NONE));
    CHECK(left == 0 && !link_orphan_no_evict(&o, &ph));
    in.phone = false;
    CHECK_EQ(link_orphan_step(&o, &ph, &in, 3 * HOUR_MS, MAX_S, &left), R(NONE));
    in.gps = true;
    CHECK_EQ(link_orphan_step(&o, &ph, &in, 7 * HOUR_MS - 1, MAX_S, &left), R(NONE));
    CHECK_EQ(link_orphan_step(&o, &ph, &in, 7 * HOUR_MS, MAX_S, &left), R(ORPHAN_LIMIT));

    // Not surveying: nothing to stop.
    link_orphan_init(&o);
    in = away(10 * HOUR_MS);
    in.surveying = false;
    CHECK_EQ(link_orphan_step(&o, &ph, &in, 10 * HOUR_MS, MAX_S, &left), R(NONE));
    CHECK(left == 0 && !link_orphan_no_evict(&o, &ph));
}

static void test_holds(void)
{
    const link_orphan_phone_t acked = {.acked = true, .window_s = 7200};
    const link_orphan_phone_t acked_no_window = {.acked = true, .window_s = 0};
    const link_orphan_phone_t v10 = {.acked = false, .window_s = 0};
    CHECK(link_orphan_holds(&acked, R(STORAGE_FULL), true, 10));
    CHECK(link_orphan_holds(&acked, R(LOCATION_WINDOW), true, 10));
    CHECK(link_orphan_holds(&acked, R(ORPHAN_LIMIT), true, 10));
    CHECK(link_orphan_holds(&acked_no_window, R(ORPHAN_TIMEOUT), true, 10));
    CHECK(!link_orphan_holds(&v10, R(ORPHAN_TIMEOUT), true, 10));  // 1.0 phones: today's power-off
    CHECK(link_orphan_holds(&acked, R(STOP), true, 10));  // the phone stopped it, records left
    CHECK(link_orphan_holds(&acked, R(OTA), true, 10));   // an update that failed
    CHECK(!link_orphan_holds(&v10, R(STOP), true, 10));
    CHECK(!link_orphan_holds(&acked, R(STOP), false, 10));  // surveying again
    CHECK(!link_orphan_holds(&acked, R(NONE), true, 10));
    CHECK(!link_orphan_holds(&acked, R(STORAGE_FULL), true, 0));   // all collected
    CHECK(!link_orphan_holds(&acked, R(STORAGE_FULL), false, 10)); // surveying again
}

// The hard limit fits the record ring: never above what it holds at 128
// bytes a second, never below 5 minutes, never above the build option.
static void test_max_s(void)
{
    const size_t KIB = 1024, MIB = 1024 * 1024;
    CHECK_EQ(link_orphan_max_s(MAX_S, 4 * MIB), MAX_S);
    CHECK_EQ(link_orphan_max_s(MAX_S, 2 * MIB), MAX_S);  // 16384 s
    CHECK_EQ(link_orphan_max_s(MAX_S, 1 * MIB), 8192);
    CHECK_EQ(link_orphan_max_s(MAX_S, 512 * KIB), 4096);
    CHECK_EQ(link_orphan_max_s(MAX_S, 128 * KIB), 1024);
    CHECK_EQ(link_orphan_max_s(MAX_S, 24 * KIB), 300);  // 192 s: the 5 minute floor
    CHECK_EQ(link_orphan_max_s(MAX_S, 0), 300);
    CHECK_EQ(link_orphan_max_s(600, 4 * MIB), 600);  // the build option is lower
    CHECK_EQ(link_orphan_max_s(300, 24 * KIB), 300);
    CHECK_EQ(link_orphan_max_s(1440u * 60u, (size_t)7 * MIB), 57344);
    // The limit it gives stops an orphaned survey at that time.
    const link_orphan_phone_t ph = {.acked = true, .window_s = 0x7FFFFFFF};
    link_orphan_t o;
    link_orphan_init(&o);
    link_orphan_in_t in = away(-1);
    uint32_t max_s = link_orphan_max_s(MAX_S, 24 * KIB);
    CHECK_EQ(link_orphan_step(&o, &ph, &in, 0, max_s, NULL), R(NONE));
    CHECK_EQ(link_orphan_step(&o, &ph, &in, 300 * 1000 - 1, max_s, NULL), R(NONE));
    CHECK_EQ(link_orphan_step(&o, &ph, &in, 300 * 1000, max_s, NULL), R(ORPHAN_LIMIT));
}

void test_orphan(void)
{
    test_timeout_rule();
    test_acked_rules();
    test_holds();
    test_max_s();
}
