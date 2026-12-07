// Bounded byte ring of variable-length entries (encoded records or raw
// frames). When full it drops the oldest entries, so producers never wait.
// Entries are numbered consecutively (the record rseq, protocol.md section 8):
// the oldest has tail_rseq, the next stored one gets tail_rseq + entries.
// Cursors read entries without removing them. Not thread-safe: the caller
// holds a lock. Pure C, host-testable.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Per-entry overhead: u16 length and a one-byte tag.
#define LINK_RING_ENTRY_HEADER 3

typedef struct {
    uint8_t *buf;
    size_t cap;
    size_t head;  // next write offset
    size_t tail;  // oldest entry offset
    size_t used;  // bytes in use, headers included
    uint32_t entries;
    uint32_t dropped;  // entries evicted to make room, plus entries too large to store
    uint32_t tail_rseq;  // number of the oldest entry (of the next one when empty)
} link_ring_t;

// A read position: the entry numbered rseq, at byte offset off. Valid while
// that entry is stored or rseq is the next number; link_ring_cursor_fix moves
// a cursor whose entry was evicted or freed up to the oldest entry.
typedef struct {
    size_t off;
    uint32_t rseq;
} link_ring_cursor_t;

// Numbering starts at 1.
void link_ring_init(link_ring_t *r, uint8_t *buf, size_t cap);

// Discards every entry without counting them as dropped. Numbering goes on.
void link_ring_clear(link_ring_t *r);

// Discards every entry without counting them, and numbers from first_rseq.
// Every cursor becomes invalid.
void link_ring_restart(link_ring_t *r, uint32_t first_rseq);

// Number the next stored entry gets.
static inline uint32_t link_ring_next_rseq(const link_ring_t *r)
{
    return r->tail_rseq + r->entries;
}

// True if an entry of len bytes fits without evicting anything.
bool link_ring_has_room(const link_ring_t *r, size_t len);

// Stores an entry, evicting the oldest ones as needed. Returns the number of
// entries evicted, or -1 if this entry can never fit (it is counted as
// dropped). An empty entry is ignored and returns 0.
int link_ring_push(link_ring_t *r, uint8_t tag, const uint8_t *data, size_t len);

// Tag and length of the oldest entry. False when empty.
bool link_ring_peek(const link_ring_t *r, uint8_t *tag, size_t *len);

// Copies the oldest entry into out and removes it. Returns its length, or 0
// when the ring is empty or out_cap is too small (the entry stays).
size_t link_ring_pop(link_ring_t *r, uint8_t *out, size_t out_cap, uint8_t *tag);

// Removes the oldest entry without copying it.
void link_ring_discard(link_ring_t *r);

// Removes the oldest entries numbered up to rseq, at most max of them.
// Returns how many it removed (not counted as dropped).
uint32_t link_ring_free_through(link_ring_t *r, uint32_t rseq, uint32_t max);

// 0 to 100.
unsigned link_ring_fill_percent(const link_ring_t *r);

// --- Cursors ---

// At the oldest entry, or at the next number (nothing to read).
void link_ring_cursor_tail(const link_ring_t *r, link_ring_cursor_t *c);
void link_ring_cursor_head(const link_ring_t *r, link_ring_cursor_t *c);

// Moves a cursor below the oldest entry up to it (also one past the next
// number back to the head, which only a bug produces).
void link_ring_cursor_fix(const link_ring_t *r, link_ring_cursor_t *c);

// Tag and length of the entry at a valid cursor. False at the head.
bool link_ring_cursor_peek(const link_ring_t *r, const link_ring_cursor_t *c, uint8_t *tag, size_t *len);

// Copies the entry at a valid cursor into out and moves the cursor to the
// next one. Returns its length, or 0 at the head or when out_cap is too small
// (the cursor stays).
size_t link_ring_cursor_read(const link_ring_t *r, link_ring_cursor_t *c, uint8_t *out, size_t out_cap,
                             uint8_t *tag);

// Moves a valid cursor to the next entry without copying. False at the head.
bool link_ring_cursor_skip(const link_ring_t *r, link_ring_cursor_t *c);

// Bytes (entry headers included) from the oldest entry up to a valid cursor.
size_t link_ring_bytes_before(const link_ring_t *r, const link_ring_cursor_t *c);

#ifdef __cplusplus
}
#endif
