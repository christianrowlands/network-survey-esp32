#include "display_format.h"

#include <stdio.h>

void dm_fmt_count(char *buf, size_t len, uint32_t n, bool full)
{
    const char *plus = full ? "+" : "";
    if (n >= 1000000) {
        snprintf(buf, len, "%u.%uM%s", (unsigned)(n / 1000000), (unsigned)(n / 100000 % 10), plus);
    } else if (n >= 10000) {
        snprintf(buf, len, "%uk%s", (unsigned)(n / 1000), plus);
    } else if (n >= 1000) {
        snprintf(buf, len, "%u,%03u%s", (unsigned)(n / 1000), (unsigned)(n % 1000), plus);
    } else {
        snprintf(buf, len, "%u%s", (unsigned)n, plus);
    }
}

void dm_fmt_clock(char *buf, size_t len, uint64_t ms)
{
    uint64_t s = ms / 1000;
    if (s >= 3600) {
        snprintf(buf, len, "%u:%02u:%02u", (unsigned)(s / 3600), (unsigned)(s / 60 % 60), (unsigned)(s % 60));
    } else {
        snprintf(buf, len, "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
    }
}

void dm_fmt_countdown(char *buf, size_t len, uint32_t ms)
{
    uint32_t s = (uint32_t)(((uint64_t)ms + 999) / 1000);
    snprintf(buf, len, "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
}

void dm_fmt_ago(char *buf, size_t len, uint64_t ms)
{
    uint64_t s = ms / 1000;
    if (s == 0) {
        snprintf(buf, len, "now");
    } else if (s < 60) {
        snprintf(buf, len, "%u s ago", (unsigned)s);
    } else if (s < 3600) {
        snprintf(buf, len, "%u min ago", (unsigned)(s / 60));
    } else if (s < 24 * 3600) {
        snprintf(buf, len, "%u h ago", (unsigned)(s / 3600));
    } else {
        snprintf(buf, len, "%u d ago", (unsigned)(s / (24 * 3600)));
    }
}

void dm_fmt_uptime(char *buf, size_t len, uint64_t ms)
{
    uint64_t m = ms / 60000;
    if (m >= 24 * 60) {
        snprintf(buf, len, "%u d %u h", (unsigned)(m / (24 * 60)), (unsigned)(m / 60 % 24));
    } else if (m >= 60) {
        snprintf(buf, len, "%u h %u m", (unsigned)(m / 60), (unsigned)(m % 60));
    } else if (m > 0) {
        snprintf(buf, len, "%u m", (unsigned)m);
    } else {
        snprintf(buf, len, "%u s", (unsigned)(ms / 1000));
    }
}

void dm_fmt_time_left(char *buf, size_t len, uint32_t minutes)
{
    if (minutes >= 60) {
        snprintf(buf, len, "%u h", (unsigned)(minutes / 60));
    } else if (minutes >= 10) {
        snprintf(buf, len, "%u min", (unsigned)(minutes / 10 * 10));
    } else {
        snprintf(buf, len, "<10 min");
    }
}

void dm_fmt_mb(char *buf, size_t len, uint32_t bytes)
{
    uint32_t tenths = bytes / 100000;
    snprintf(buf, len, "%u.%u", (unsigned)(tenths / 10), (unsigned)(tenths % 10));
}

void dm_fmt_minutes(char *buf, size_t len, uint32_t minutes)
{
    if (minutes >= 100) {
        snprintf(buf, len, "%u h", (unsigned)(minutes / 60));
    } else {
        snprintf(buf, len, "%u min", (unsigned)minutes);
    }
}
