// Short histories the screen keeps while it runs (also while dark): counts
// for the per-minute deltas, frames/s for the sparkline, and which channels
// the radio visited lately for the hop strip. Pure, host tested; display.c
// owns one of each and feeds it from sample().
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "display_model.h"

// Counts every 10 s; 7 samples span the last minute.
#define DS_COUNTS_N 7
#define DS_COUNTS_EVERY_MS 10000u
// Frames/s every 2 s.
#define DS_SPARK_EVERY_MS 2000u
// A channel stays "visited" this long after the radio left it.
#define DS_VISITED_MS 10000u

typedef struct {
    uint64_t at_ms[DS_COUNTS_N];
    uint32_t counts[DS_COUNTS_N][3];  // APs, clients, BLE devices
    uint8_t n, head;                  // head: the next slot to write
} ds_counts_t;

typedef struct {
    uint16_t v[DM_SPARK_N];
    uint8_t n, head;
    uint64_t last_ms;
} ds_spark_t;

typedef struct {
    uint64_t seen_ms[DM_CHANNELS];
    uint64_t ever;  // bits with a valid seen_ms
} ds_visited_t;

// Start over (a new survey).
void ds_counts_reset(ds_counts_t *r);
// Takes a sample when DS_COUNTS_EVERY_MS passed since the last one.
void ds_counts_push(ds_counts_t *r, uint64_t now_ms, uint32_t aps, uint32_t clients, uint32_t ble);
// Growth per minute of count i (0 APs, 1 clients, 2 BLE) over the samples
// held, -1 until there are two. A count that went down (cleared) gives 0.
int32_t ds_counts_per_min(const ds_counts_t *r, int i);

void ds_spark_reset(ds_spark_t *s);
// Takes a sample when DS_SPARK_EVERY_MS passed since the last one.
void ds_spark_push(ds_spark_t *s, uint64_t now_ms, uint32_t frames_per_s);
// Copies the history oldest first; returns how many.
uint8_t ds_spark_copy(const ds_spark_t *s, uint16_t out[DM_SPARK_N]);

void ds_visited_reset(ds_visited_t *v);
// Adds the channels in mask (from sniffer_take_visited) and returns those
// seen within DS_VISITED_MS.
uint64_t ds_visited_update(ds_visited_t *v, uint64_t mask, uint64_t now_ms);
