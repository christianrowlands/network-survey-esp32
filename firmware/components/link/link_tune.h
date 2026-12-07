// Link sizing rules with no ESP-IDF dependency, so the host tests cover them:
// the record ring's PSRAM fallback ladder and Records frames cut to whole
// link-layer PDUs.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Ring sizes below the configured top go down in whole steps of this size.
#define LINK_RING_STEP (1024 * 1024)

// The i-th record ring size to try (i from 0), largest first: top, then every
// whole LINK_RING_STEP below it down to one step. Returns 0 past the end. For
// a 4 MiB top: 4, 3, 2, 1 MiB; for 3.5 MiB: 3.5, 3, 2, 1 MiB.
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

#ifdef __cplusplus
}
#endif
