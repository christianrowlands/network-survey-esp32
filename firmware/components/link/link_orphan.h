// The orphan policy (docs/protocol.md section 5, "Surveying with no phone"):
// when a board that surveys with no bonded phone stops, and whether its
// records may be overwritten meanwhile. The rule comes from the last bonded
// phone that completed a compatible Hello. Also when a board that stopped
// that way holds records for a phone (the power-off hold).
//
// Pure C, host tested in test/host/link_stream.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ns_board.pb.h"

#ifdef __cplusplus
extern "C" {
#endif

// The protocol 1.0 rule: stop this long after the phone left.
#define LINK_ORPHAN_TIMEOUT_MS (5u * 60u * 1000u)

// Sparse capture rate the orphan hard limit assumes for the record ring:
// a ring holds ring_bytes / LINK_ORPHAN_SPARSE_BPS seconds of it.
#define LINK_ORPHAN_SPARSE_BPS 128u

// The last bonded phone's Hello.
typedef struct {
    bool acked;         // records_ack
    uint32_t window_s;  // location_window_s, 0 unknown
} link_orphan_phone_t;

typedef struct {
    int64_t since_ms;  // when the phone left a survey, -1 while not orphaned
} link_orphan_t;

typedef struct {
    bool surveying;
    bool phone;         // a bonded phone is connected
    bool gps;           // BoardInfo.gps_present: records carry their own fixes
    bool storage_full;  // a record was dropped rather than overwrite a stored one
    int64_t oldest_ms;  // age of the oldest stored record, -1 if none
} link_orphan_in_t;

void link_orphan_init(link_orphan_t *o);

// The 1.1 rules apply: the phone acks and gave a location window.
bool link_orphan_acked_rule(const link_orphan_phone_t *ph);

// Called once a second. Returns why the survey must stop now, or
// STOP_REASON_NONE. max_s is the hard limit (HelloResult.orphan_max_s).
// left_ms (may be NULL) gets the time until the earliest timed stop while
// orphaned, else 0 (at least 1 while orphaned).
ns_board_v1_StopReason link_orphan_step(link_orphan_t *o, const link_orphan_phone_t *ph, const link_orphan_in_t *in,
                                        int64_t now_ms, uint32_t max_s, uint32_t *left_ms);

// The hard limit (HelloResult.orphan_max_s) for a build option of config_s
// and a record ring of ring_bytes: never above the time the ring holds at
// LINK_ORPHAN_SPARSE_BPS, never below the 1.0 rule's 5 minutes, never above
// config_s. Every ring of 2 MiB or more keeps the 4 hour default.
uint32_t link_orphan_max_s(uint32_t config_s, size_t ring_bytes);

// New records must not overwrite stored ones: orphaned under the 1.1 rules.
bool link_orphan_no_evict(const link_orphan_t *o, const link_orphan_phone_t *ph);

// The board holds records for a phone after any stop (owner decision,
// protocol.md section 5): the phone acks, a survey ended since boot (an
// orphan stop, the phone's Stop or an update), the board is idle and records
// are stored. The automatic power-off waits while this is true
// (power_policy.h).
bool link_orphan_holds(const link_orphan_phone_t *ph, ns_board_v1_StopReason last_stop, bool idle,
                       uint32_t stored_records);

#ifdef __cplusplus
}
#endif
