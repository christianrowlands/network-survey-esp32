// Ring ladder and LL PDU alignment (link_tune.h). Pure C.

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
    if (top % LINK_RING_STEP == 0) {
        below--;
    }
    if ((size_t)i > below) {
        return 0;
    }
    return (below - (size_t)(i - 1)) * LINK_RING_STEP;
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
