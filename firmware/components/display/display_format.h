// Number and time formats for the status screen. Pure, host tested. Each
// writes a NUL-terminated string of at most len - 1 bytes.
#pragma once

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

// "9,999" below 10,000, then "48k", then "1.2M". full adds "+" (the count
// stopped growing).
void dm_fmt_count(char *buf, size_t len, uint32_t n, bool full);

// Elapsed time, rounded down: "m:ss" under an hour, then "h:mm:ss".
void dm_fmt_clock(char *buf, size_t len, uint64_t ms);

// A countdown, rounded up so it never shows 0:00 while time is left: "m:ss".
void dm_fmt_countdown(char *buf, size_t len, uint32_t ms);

// How long ago: "now", "12 s ago", "18 min ago", "5 h ago", "3 d ago".
void dm_fmt_ago(char *buf, size_t len, uint64_t ms);

// Uptime: "45 s", "12 m", "2 h 14 m", "9 d 23 h".
void dm_fmt_uptime(char *buf, size_t len, uint64_t ms);

// Battery time left, rounded down so it never promises too much: "<10 min",
// "40 min" (10 minute steps) under an hour, then whole hours "7 h".
void dm_fmt_time_left(char *buf, size_t len, uint32_t minutes);

// Bytes as megabytes with one decimal, rounded down: "1.1".
void dm_fmt_mb(char *buf, size_t len, uint32_t bytes);

// A setting in minutes, short enough for one line: "30 min", then "2 h"
// from 100 minutes (rounded down).
void dm_fmt_minutes(char *buf, size_t len, uint32_t minutes);
