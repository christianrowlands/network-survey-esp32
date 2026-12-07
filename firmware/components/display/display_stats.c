#include "display_stats.h"

#include <string.h>

void ds_counts_reset(ds_counts_t *r)
{
    memset(r, 0, sizeof(*r));
}

void ds_counts_push(ds_counts_t *r, uint64_t now_ms, uint32_t aps, uint32_t clients, uint32_t ble)
{
    if (r->n > 0) {
        uint8_t last = (uint8_t)((r->head + DS_COUNTS_N - 1) % DS_COUNTS_N);
        if (now_ms - r->at_ms[last] < DS_COUNTS_EVERY_MS) {
            return;
        }
    }
    r->at_ms[r->head] = now_ms;
    r->counts[r->head][0] = aps;
    r->counts[r->head][1] = clients;
    r->counts[r->head][2] = ble;
    r->head = (uint8_t)((r->head + 1) % DS_COUNTS_N);
    if (r->n < DS_COUNTS_N) {
        r->n++;
    }
}

int32_t ds_counts_per_min(const ds_counts_t *r, int i)
{
    if (r->n < 2 || i < 0 || i > 2) {
        return -1;
    }
    uint8_t newest = (uint8_t)((r->head + DS_COUNTS_N - 1) % DS_COUNTS_N);
    uint8_t oldest = (uint8_t)((r->head + DS_COUNTS_N - r->n) % DS_COUNTS_N);
    uint64_t span = r->at_ms[newest] - r->at_ms[oldest];
    uint32_t a = r->counts[oldest][i], b = r->counts[newest][i];
    if (span == 0 || b <= a) {
        return 0;
    }
    uint64_t per_min = (uint64_t)(b - a) * 60000 / span;
    return per_min > INT32_MAX ? INT32_MAX : (int32_t)per_min;
}

void ds_spark_reset(ds_spark_t *s)
{
    memset(s, 0, sizeof(*s));
}

void ds_spark_push(ds_spark_t *s, uint64_t now_ms, uint32_t frames_per_s)
{
    if (s->n > 0 && now_ms - s->last_ms < DS_SPARK_EVERY_MS) {
        return;
    }
    s->last_ms = now_ms;
    s->v[s->head] = (uint16_t)(frames_per_s > UINT16_MAX ? UINT16_MAX : frames_per_s);
    s->head = (uint8_t)((s->head + 1) % DM_SPARK_N);
    if (s->n < DM_SPARK_N) {
        s->n++;
    }
}

uint8_t ds_spark_copy(const ds_spark_t *s, uint16_t out[DM_SPARK_N])
{
    uint8_t first = (uint8_t)((s->head + DM_SPARK_N - s->n) % DM_SPARK_N);
    for (uint8_t i = 0; i < s->n; i++) {
        out[i] = s->v[(first + i) % DM_SPARK_N];
    }
    return s->n;
}

void ds_visited_reset(ds_visited_t *v)
{
    memset(v, 0, sizeof(*v));
}

uint64_t ds_visited_update(ds_visited_t *v, uint64_t mask, uint64_t now_ms)
{
    uint64_t recent = 0;
    for (int i = 0; i < DM_CHANNELS; i++) {
        uint64_t bit = 1ULL << i;
        if (mask & bit) {
            v->seen_ms[i] = now_ms;
            v->ever |= bit;
        }
        if ((v->ever & bit) && now_ms - v->seen_ms[i] < DS_VISITED_MS) {
            recent |= bit;
        }
    }
    return recent;
}
