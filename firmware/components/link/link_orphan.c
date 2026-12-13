// The orphan policy (link_orphan.h). Pure C, host tested.

#include "link_orphan.h"

#define REASON(name) ns_board_v1_StopReason_STOP_REASON_##name

void link_orphan_init(link_orphan_t *o)
{
    o->since_ms = -1;
}

bool link_orphan_acked_rule(const link_orphan_phone_t *ph)
{
    return ph->acked && ph->window_s > 0;
}

ns_board_v1_StopReason link_orphan_step(link_orphan_t *o, const link_orphan_phone_t *ph, const link_orphan_in_t *in,
                                        int64_t now_ms, uint32_t max_s, uint32_t *left_ms)
{
    ns_board_v1_StopReason reason = REASON(NONE);
    int64_t left = 0;
    if (in->phone || !in->surveying) {
        o->since_ms = -1;
    } else {
        if (o->since_ms < 0) {
            o->since_ms = now_ms;
        }
        int64_t away = now_ms - o->since_ms;
        if (!link_orphan_acked_rule(ph)) {
            if (away >= (int64_t)LINK_ORPHAN_TIMEOUT_MS) {
                reason = REASON(ORPHAN_TIMEOUT);
            }
            left = (int64_t)LINK_ORPHAN_TIMEOUT_MS - away;
        } else {
            int64_t limit_ms = (int64_t)max_s * 1000;
            int64_t window_ms = (int64_t)ph->window_s * 1000;
            int64_t oldest = in->oldest_ms > 0 ? in->oldest_ms : 0;
            if (in->storage_full) {
                reason = REASON(STORAGE_FULL);
            } else if (!in->gps && in->oldest_ms >= 0 && oldest >= window_ms) {
                reason = REASON(LOCATION_WINDOW);
            } else if (away >= limit_ms) {
                reason = REASON(ORPHAN_LIMIT);
            }
            left = limit_ms - away;
            if (!in->gps && window_ms - oldest < left) {
                left = window_ms - oldest;
            }
        }
        if (reason != REASON(NONE)) {
            o->since_ms = -1;
            left = 0;
        } else if (left < 1) {
            left = 1;
        }
    }
    if (left_ms != NULL) {
        *left_ms = left > (int64_t)UINT32_MAX ? UINT32_MAX : (uint32_t)left;
    }
    return reason;
}

uint32_t link_orphan_max_s(uint32_t config_s, size_t ring_bytes)
{
    uint64_t fit_s = (uint64_t)ring_bytes / LINK_ORPHAN_SPARSE_BPS;
    uint64_t floor_s = LINK_ORPHAN_TIMEOUT_MS / 1000u;
    if (fit_s < floor_s) {
        fit_s = floor_s;
    }
    return (uint64_t)config_s < fit_s ? config_s : (uint32_t)fit_s;
}

bool link_orphan_no_evict(const link_orphan_t *o, const link_orphan_phone_t *ph)
{
    return o->since_ms >= 0 && link_orphan_acked_rule(ph);
}

bool link_orphan_holds(const link_orphan_phone_t *ph, ns_board_v1_StopReason last_stop, bool idle,
                       uint32_t stored_records)
{
    // Any stop: an orphan stop, the phone's Stop (a drain the phone ended at a
    // stall leaves records behind), or an update that failed.
    return ph->acked && last_stop != REASON(NONE) && idle && stored_records > 0;
}
