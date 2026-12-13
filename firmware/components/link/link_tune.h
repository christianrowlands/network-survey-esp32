// Link sizing rules with no ESP-IDF dependency, so the host tests cover them:
// the record ring's PSRAM fallback ladder, Records frames cut to whole
// link-layer PDUs and the transmit buffer gate for Records and Raw.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Ring sizes below the configured top go down in whole steps of this size,
// then by halving down to LINK_RING_MIN_PSRAM.
#define LINK_RING_STEP (1024 * 1024)
#define LINK_RING_MIN_PSRAM (128 * 1024)

// The i-th record ring size to try (i from 0), largest first: top, then every
// whole LINK_RING_STEP below it down to one step, then half a step, a
// quarter and an eighth (each only when below top). Returns 0 past the end.
// For a 4 MiB top: 4, 3, 2, 1 MiB, 512, 256, 128 KiB; for 3.5 MiB: 3.5, 3,
// 2, 1 MiB, 512, 256, 128 KiB.
size_t link_ring_ladder(size_t top, int i);

// A PSRAM ring of size bytes is worth trying: one free block holds it, and at
// least reserve bytes of PSRAM stay free after it for later users.
bool link_ring_fits(size_t size, size_t free_bytes, size_t largest_block, size_t reserve);

// L2CAP basic header in front of every ATT PDU (length and channel ID).
#define LINK_L2CAP_HEADER 4
// LL data PDU payload with Data Length Extension (the MIC, when encrypted,
// comes on top of these octets).
#define LINK_LL_OCTETS_DLE 251
// LL data PDU payload without DLE (the Bluetooth 4.0 size).
#define LINK_LL_OCTETS_MIN 27

// Largest notification value of at most payload bytes whose ATT and L2CAP
// headers make it fill whole LL PDUs of ll_octets: k * ll_octets - 7. With
// DLE, MTU 517 (payload 514) gives 495 (2 PDUs, where 514 needs 3 with the
// last carrying 19 bytes), and MTU 293 (payload 290) gives 244 (1 PDU).
// Returns payload unchanged when not even one full PDU fits or the result
// would be below min_payload.
size_t link_frame_align_ll(size_t payload, uint16_t ll_octets, size_t min_payload);

// Records and Raw stop while fewer than the reserve of the notification
// buffers are free, keeping buffers for Status and Control.
#define LINK_TX_RESERVE_MIN 10
// A gate closed this long lets one notification through as a probe, then
// waits this long again while the free count stays below the reserve: a pool
// whose counts stop moving (the controller's pools on the C5 and C6 count
// oddly) must never stop Records for good, yet a busy pool keeps its reserve
// for Status and Control. The stack's own ENOMEM still holds frames back.
#define LINK_TX_GATE_MAX_MS 1000

// The reserve for total blocks: a quarter, at least LINK_TX_RESERVE_MIN, at
// most half of them (so the gate can open at all); 0 when total is 0 or
// less.
int link_tx_reserve(int total);

typedef enum {
    LINK_TX_CLOSED,  // wait
    LINK_TX_OPEN,    // enough blocks free
    LINK_TX_PROBE,   // closed for LINK_TX_GATE_MAX_MS: one notification may go
} link_tx_gate_t;

// One decision of the gate at now_ms. *closed_since_ms holds when the gate
// last started refusing (-1 while open; start it at -1): it is cleared when
// free_blocks reaches the reserve, set on the first refusal, and restarted on
// every probe, so at most one probe passes per LINK_TX_GATE_MAX_MS while the
// pool stays below the reserve.
link_tx_gate_t link_tx_gate_step(int64_t *closed_since_ms, int free_blocks, int reserve, int64_t now_ms);

#ifdef __cplusplus
}
#endif
