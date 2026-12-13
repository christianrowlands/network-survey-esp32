// Ring ladder, LL PDU alignment and the transmit gate (link_tune.h). Pure C.

#include "link_tune.h"

#include "link_frame.h"

size_t link_ring_ladder(size_t top, int i)
{
    if (i < 0 || top == 0) {
        return 0;
    }
    if (i == 0) {
        return top;
    }
    // Whole steps strictly below top: a top of exactly 4 steps continues at
    // 3, a top of 3.5 steps at 3.
    size_t below = top / LINK_RING_STEP;
    if (top % LINK_RING_STEP == 0 && below > 0) {
        below--;
    }
    if ((size_t)i <= below) {
        return (below - (size_t)(i - 1)) * LINK_RING_STEP;
    }
    // Then halves of a step, each only when below top.
    size_t n = below;
    for (size_t size = LINK_RING_STEP / 2; size >= LINK_RING_MIN_PSRAM; size /= 2) {
        if (size < top && ++n == (size_t)i) {
            return size;
        }
    }
    return 0;
}

bool link_ring_fits(size_t size, size_t free_bytes, size_t largest_block, size_t reserve)
{
    return size > 0 && size <= largest_block && size <= free_bytes && free_bytes - size >= reserve;
}

size_t link_frame_align_ll(size_t payload, uint16_t ll_octets, size_t min_payload)
{
    const size_t headers = LINK_ATT_HEADER + LINK_L2CAP_HEADER;
    if (ll_octets == 0) {
        return payload;
    }
    size_t pdus = (payload + headers) / ll_octets;
    if (pdus == 0) {
        return payload;
    }
    size_t aligned = pdus * ll_octets - headers;
    return aligned >= min_payload ? aligned : payload;
}

int link_tx_reserve(int total)
{
    if (total <= 0) {
        return 0;
    }
    int reserve = total / 4 > LINK_TX_RESERVE_MIN ? total / 4 : LINK_TX_RESERVE_MIN;
    return reserve < total / 2 ? reserve : total / 2;
}

link_tx_gate_t link_tx_gate_step(int64_t *closed_since_ms, int free_blocks, int reserve, int64_t now_ms)
{
    if (free_blocks >= reserve) {
        *closed_since_ms = -1;
        return LINK_TX_OPEN;
    }
    if (*closed_since_ms < 0) {
        *closed_since_ms = now_ms;
        return LINK_TX_CLOSED;
    }
    if (now_ms - *closed_since_ms < LINK_TX_GATE_MAX_MS) {
        return LINK_TX_CLOSED;
    }
    *closed_since_ms = now_ms;
    return LINK_TX_PROBE;
}
