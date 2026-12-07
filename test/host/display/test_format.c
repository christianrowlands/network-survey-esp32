// Host tests for the screen's number and time formats and its short
// histories (per-minute counts, frames/s, visited channels).

#include "check.h"
#include "display_format.h"
#include "display_stats.h"

static const char *fmt_count(uint32_t n, bool full)
{
    static char buf[16];
    dm_fmt_count(buf, sizeof(buf), n, full);
    return buf;
}

void test_format(void)
{
    char b[24];
    CHECK_STR(fmt_count(0, false), "0");
    CHECK_STR(fmt_count(999, false), "999");
    CHECK_STR(fmt_count(1284, false), "1,284");
    CHECK_STR(fmt_count(8888, true), "8,888+");
    CHECK_STR(fmt_count(9999, false), "9,999");
    CHECK_STR(fmt_count(10000, false), "10k");
    CHECK_STR(fmt_count(48123, false), "48k");
    CHECK_STR(fmt_count(999999, true), "999k+");
    CHECK_STR(fmt_count(1234567, false), "1.2M");
    CHECK_STR(fmt_count(4294967295u, false), "4294.9M");

    dm_fmt_clock(b, sizeof(b), 0);
    CHECK_STR(b, "0:00");
    dm_fmt_clock(b, sizeof(b), 59999);
    CHECK_STR(b, "0:59");
    dm_fmt_clock(b, sizeof(b), 3599999);
    CHECK_STR(b, "59:59");
    dm_fmt_clock(b, sizeof(b), 3600000);
    CHECK_STR(b, "1:00:00");
    dm_fmt_clock(b, sizeof(b), (10 * 3600 + 2 * 60 + 34) * 1000ULL);
    CHECK_STR(b, "10:02:34");

    dm_fmt_countdown(b, sizeof(b), 47000);
    CHECK_STR(b, "0:47");
    dm_fmt_countdown(b, sizeof(b), 1);
    CHECK_STR(b, "0:01");  // never 0:00 while time is left
    dm_fmt_countdown(b, sizeof(b), 252000);
    CHECK_STR(b, "4:12");
    dm_fmt_countdown(b, sizeof(b), 0);
    CHECK_STR(b, "0:00");

    dm_fmt_ago(b, sizeof(b), 999);
    CHECK_STR(b, "now");
    dm_fmt_ago(b, sizeof(b), 2000);
    CHECK_STR(b, "2 s ago");
    dm_fmt_ago(b, sizeof(b), 59999);
    CHECK_STR(b, "59 s ago");
    dm_fmt_ago(b, sizeof(b), 60000);
    CHECK_STR(b, "1 min ago");
    dm_fmt_ago(b, sizeof(b), 18 * 60000 + 5000);
    CHECK_STR(b, "18 min ago");
    dm_fmt_ago(b, sizeof(b), 5 * 3600000ULL + 1);
    CHECK_STR(b, "5 h ago");
    dm_fmt_ago(b, sizeof(b), 3 * 86400000ULL);
    CHECK_STR(b, "3 d ago");

    dm_fmt_uptime(b, sizeof(b), 45000);
    CHECK_STR(b, "45 s");
    dm_fmt_uptime(b, sizeof(b), 12 * 60000);
    CHECK_STR(b, "12 m");
    dm_fmt_uptime(b, sizeof(b), (2 * 60 + 14) * 60000ULL);
    CHECK_STR(b, "2 h 14 m");
    dm_fmt_uptime(b, sizeof(b), (9 * 24 + 23) * 3600000ULL + 59 * 60000);
    CHECK_STR(b, "9 d 23 h");

    dm_fmt_time_left(b, sizeof(b), 0);
    CHECK_STR(b, "<10 min");
    dm_fmt_time_left(b, sizeof(b), 9);
    CHECK_STR(b, "<10 min");
    dm_fmt_time_left(b, sizeof(b), 47);
    CHECK_STR(b, "40 min");
    dm_fmt_time_left(b, sizeof(b), 59);
    CHECK_STR(b, "50 min");
    dm_fmt_time_left(b, sizeof(b), 60);
    CHECK_STR(b, "1 h");
    dm_fmt_time_left(b, sizeof(b), 7 * 60 + 59);
    CHECK_STR(b, "7 h");

    dm_fmt_mb(b, sizeof(b), 1116000);
    CHECK_STR(b, "1.1");
    dm_fmt_mb(b, sizeof(b), 1800000);
    CHECK_STR(b, "1.8");
    dm_fmt_mb(b, sizeof(b), 99999);
    CHECK_STR(b, "0.0");

    dm_fmt_minutes(b, sizeof(b), 30);
    CHECK_STR(b, "30 min");
    dm_fmt_minutes(b, sizeof(b), 99);
    CHECK_STR(b, "99 min");
    dm_fmt_minutes(b, sizeof(b), 150);
    CHECK_STR(b, "2 h");

    // Small buffers truncate instead of overrunning.
    char small[4];
    dm_fmt_count(small, sizeof(small), 8888, true);
    CHECK_STR(small, "8,8");
}

static void test_counts(void)
{
    ds_counts_t r;
    ds_counts_reset(&r);
    CHECK_EQ(ds_counts_per_min(&r, 0), -1);
    ds_counts_push(&r, 1000, 10, 20, 5);
    CHECK_EQ(ds_counts_per_min(&r, 0), -1);  // one sample is no rate
    ds_counts_push(&r, 5000, 99, 99, 99);    // too soon: ignored
    CHECK_EQ(r.n, 1);
    ds_counts_push(&r, 11000, 12, 40, 5);
    CHECK_EQ(ds_counts_per_min(&r, 0), 12);  // +2 in 10 s
    CHECK_EQ(ds_counts_per_min(&r, 1), 120);
    CHECK_EQ(ds_counts_per_min(&r, 2), 0);
    CHECK_EQ(ds_counts_per_min(&r, 3), -1);

    // Seven samples a minute apart in total; older ones fall out.
    ds_counts_reset(&r);
    for (uint32_t k = 0; k < 20; k++) {
        ds_counts_push(&r, 10000ULL * k, k * 2, k * 6, 0);
    }
    CHECK_EQ(r.n, DS_COUNTS_N);
    CHECK_EQ(ds_counts_per_min(&r, 0), 12);
    CHECK_EQ(ds_counts_per_min(&r, 1), 36);

    // A count that dropped (a new survey cleared it) reads 0, not a wrap.
    ds_counts_reset(&r);
    ds_counts_push(&r, 0, 500, 0, 0);
    ds_counts_push(&r, 10000, 3, 0, 0);
    CHECK_EQ(ds_counts_per_min(&r, 0), 0);
}

static void test_spark(void)
{
    ds_spark_t s;
    uint16_t out[DM_SPARK_N];
    ds_spark_reset(&s);
    CHECK_EQ(ds_spark_copy(&s, out), 0);
    ds_spark_push(&s, 0, 5);
    ds_spark_push(&s, 1000, 6);  // too soon
    ds_spark_push(&s, 2000, 70000);
    CHECK_EQ(ds_spark_copy(&s, out), 2);
    CHECK_EQ(out[0], 5);
    CHECK_EQ(out[1], 65535);  // clamped
    for (uint32_t k = 0; k < 60; k++) {
        ds_spark_push(&s, 4000 + 2000ULL * k, k);
    }
    CHECK_EQ(ds_spark_copy(&s, out), DM_SPARK_N);
    CHECK_EQ(out[0], 10);  // oldest first
    CHECK_EQ(out[DM_SPARK_N - 1], 59);
}

static void test_visited(void)
{
    ds_visited_t v;
    ds_visited_reset(&v);
    CHECK_EQ(ds_visited_update(&v, 0, 0), 0);
    CHECK_EQ(ds_visited_update(&v, 0x5, 0), 0x5);  // seen at time 0 still counts
    CHECK_EQ(ds_visited_update(&v, 1ULL << 40, 6000), 0x5 | (1ULL << 40));
    CHECK_EQ(ds_visited_update(&v, 0, 9999), 0x5 | (1ULL << 40));
    CHECK_EQ(ds_visited_update(&v, 0, 10000), 1ULL << 40);  // 10 s since bits 0 and 2
    CHECK_EQ(ds_visited_update(&v, 0x1, 16000), 0x1);
    CHECK_EQ(ds_visited_update(&v, 1ULL << 63, 16000), 0x1);  // past the last channel: ignored
}

void test_stats(void)
{
    test_counts();
    test_spark();
    test_visited();
}
