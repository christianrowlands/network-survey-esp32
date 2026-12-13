// The record stream (link_stream.h). Pure C, host tested.

#include "link_stream.h"

#include <string.h>

void link_stream_init(link_stream_t *s, link_ring_t *ring, uint32_t (*random)(void), link_refit_t refit)
{
    memset(s, 0, sizeof(*s));
    s->ring = ring;
    s->random = random;
    s->refit = refit;
}

static uint32_t draw_id(link_stream_t *s, uint32_t old)
{
    uint32_t id;
    do {
        id = s->random();
    } while (id == 0 || id == old);
    return id;
}

uint32_t link_stream_id(link_stream_t *s)
{
    if (s->stream_id == 0) {
        s->stream_id = draw_id(s, 0);
    }
    return s->stream_id;
}

bool link_stream_acked(const link_stream_t *s, uint16_t conn)
{
    return s->session && s->acked && s->conn == conn;
}

// Cursors whose records the ring evicted or freed move up to the oldest one.
static void fix_cursors(link_stream_t *s)
{
    link_ring_cursor_fix(s->ring, &s->bl);
    link_ring_cursor_fix(s->ring, &s->live);
    link_ring_cursor_fix(s->ring, &s->lstart);
    link_ring_cursor_fix(s->ring, &s->survey);
}

// Where the backlog stands: records below it were sent on this session, or
// the phone had them before its Hello.
static uint32_t backlog_pos(const link_stream_t *s)
{
    return s->bl.rseq > s->resume ? s->bl.rseq : s->resume;
}

// The rseq numbering would pass 0xFFFFFFFF: a new stream, numbered from 1.
static void restart_stream(link_stream_t *s, uint64_t now_ms)
{
    link_ring_t *r = s->ring;
    r->dropped += r->entries;
    link_ring_restart(r, 1);
    s->stream_id = draw_id(s, s->stream_id);
    s->announce = true;
    if (s->pend && s->pend_acked) {
        s->pend = false;  // its records were numbered in the old stream
    }
    // An acked session goes on in the new stream with everything live.
    s->resume = 1;
    s->live_start = 1;
    link_ring_cursor_tail(r, &s->bl);
    link_ring_cursor_tail(r, &s->live);
    s->lstart = s->live;
    s->live_since_ms = now_ms;
    s->survey = s->live;  // the old records are gone: all stored ones are new
}

link_store_t link_stream_store(link_stream_t *s, uint8_t tag, const uint8_t *rec, size_t len, bool no_evict,
                               uint64_t now_ms)
{
    link_ring_t *r = s->ring;
    if (link_ring_next_rseq(r) == UINT32_MAX) {
        restart_stream(s, now_ms);
    }
    if (no_evict && len > 0 && !link_ring_has_room(r, len)) {
        s->dropped++;
        s->unnumbered++;
        return LINK_STORE_FULL;
    }
    // The first live record waiting starts the live hold time.
    bool live_idle = s->session && s->acked && s->live.rseq == link_ring_next_rseq(r);
    if (link_ring_push(r, tag, rec, len) < 0) {
        s->unnumbered++;
        return LINK_STORE_TOO_LARGE;
    }
    if (live_idle) {
        s->live_since_ms = now_ms;
    }
    return LINK_STORE_OK;
}

void link_stream_begin(link_stream_t *s, uint16_t conn, bool acked, uint32_t hello_stream, uint32_t resume_from,
                       uint64_t now_ms, link_resume_t *out)
{
    out->first_available_rseq = link_stream_first_available(s);
    out->resume_rseq = out->first_available_rseq;
    out->next_rseq = link_ring_next_rseq(s->ring);
    if (!acked && s->session && s->acked && s->conn != conn) {
        return;  // a second phone without acks does not end another's acked session
    }
    // A frame built for the previous session. With acked delivery its records
    // are still stored and go out again. A protocol 1.0 frame's records left
    // the ring when it was built: it still goes to a 1.0 session (as in 1.0),
    // but an acked session cannot number it, so it is dropped and counted.
    if (s->pend && (s->pend_acked || acked)) {
        if (!s->pend_acked) {
            s->dropped += s->pend_count;
        }
        s->pend = false;
    }
    link_ring_t *r = s->ring;
    uint32_t tail = r->tail_rseq;
    uint32_t next = link_ring_next_rseq(r);
    s->session = true;
    s->acked = acked;
    s->conn = conn;
    s->resume = tail;
    uint32_t id = link_stream_id(s);  // drawn here at the latest, with the radio on
    if (acked && hello_stream != 0 && hello_stream == id) {
        s->resume = resume_from < tail ? tail : resume_from > next ? next : resume_from;
    }
    s->live_start = next;
    link_ring_cursor_tail(r, &s->bl);
    link_ring_cursor_head(r, &s->live);
    s->lstart = s->live;
    s->live_since_ms = now_ms;
    out->resume_rseq = s->resume;
    out->first_available_rseq = link_stream_first_available(s);
    out->next_rseq = next;
}

bool link_stream_seek(link_stream_t *s, unsigned max_steps)
{
    if (!s->session || !s->acked) {
        return true;
    }
    link_ring_cursor_fix(s->ring, &s->bl);
    for (unsigned n = 0; s->bl.rseq < s->resume; n++) {
        if (n >= max_steps) {
            return false;
        }
        if (!link_ring_cursor_skip(s->ring, &s->bl)) {
            break;
        }
    }
    return true;
}

void link_stream_end(link_stream_t *s, uint16_t conn)
{
    if (!s->session || s->conn != conn) {
        return;
    }
    if (s->pend && s->pend_acked) {
        s->pend = false;
    }
    s->session = false;
}

// ---------------------------------------------------------------------------
// Building frames

// Encoded bytes of the stored records from cursor c up to (not including)
// cursor end. Both valid, c not after end.
static size_t bytes_between(const link_ring_t *r, const link_ring_cursor_t *c, const link_ring_cursor_t *end)
{
    size_t with_headers = link_ring_bytes_before(r, end) - link_ring_bytes_before(r, c);
    return with_headers - (size_t)(end->rseq - c->rseq) * LINK_RING_ENTRY_HEADER;
}

// Picks the region to send from. Returns the cursor, or NULL for nothing.
static link_ring_cursor_t *pick_region(link_stream_t *s, size_t payload, uint64_t now_ms, uint32_t *end,
                                       bool *backlog)
{
    link_ring_t *r = s->ring;
    uint32_t next = link_ring_next_rseq(r);
    bool backlog_left = s->bl.rseq < s->live_start;
    uint32_t live_waiting = next - s->live.rseq;
    if (live_waiting > 0) {
        link_ring_cursor_t head;
        link_ring_cursor_head(r, &head);
        bool due = !backlog_left || live_waiting >= LINK_BATCH_MAX_RECORDS ||
                   now_ms - s->live_since_ms >= LINK_LIVE_HOLD_MS || bytes_between(r, &s->live, &head) >= payload;
        if (due) {
            *end = next;
            *backlog = false;
            return &s->live;
        }
    }
    if (backlog_left) {
        *end = s->live_start;
        *backlog = true;
        return &s->bl;
    }
    return NULL;
}

// Moves c past the record it is at: without acked delivery the record leaves
// the ring (c is then the tail).
static void step(link_stream_t *s, link_ring_cursor_t *c, bool keep)
{
    if (keep) {
        link_ring_cursor_skip(s->ring, c);
    } else {
        link_ring_discard(s->ring);
        link_ring_cursor_tail(s->ring, c);
    }
}

size_t link_stream_build(link_stream_t *s, uint16_t conn, uint8_t *buf, size_t payload, uint64_t now_ms,
                         int *count)
{
    *count = 0;
    if (s->pend) {
        return 0;
    }
    link_ring_t *r = s->ring;
    bool acked = link_stream_acked(s, conn);
    if (acked && s->announce) {
        return 0;  // a new stream: its Status goes first
    }
    link_ring_cursor_t tail;
    link_ring_cursor_t *c = &tail;
    uint32_t end = link_ring_next_rseq(r);
    bool backlog = false;
    if (acked) {
        fix_cursors(s);
        if (!link_stream_seek(s, LINK_STREAM_SEEK_STEPS)) {
            return 0;  // the next call goes on seeking
        }
        c = pick_region(s, payload, now_ms, &end, &backlog);
        if (c == NULL) {
            return 0;
        }
    } else if (s->session && s->acked) {
        return 0;  // another connection's acked session holds these records
    } else {
        link_ring_cursor_tail(r, &tail);
    }

    size_t max = link_batch_max_record(payload);
    link_batch_t b;
    bool started = false;
    unsigned skips = 0;
    while (c->rseq < end) {
        uint8_t tag;
        size_t len;
        link_ring_cursor_peek(r, c, &tag, &len);
        bool synced = (tag & LINK_TAG_SYNCED) != 0;
        if (started && (synced != b.time_synced || b.count >= LINK_BATCH_MAX_RECORDS)) {
            break;
        }
        const uint8_t *data = s->rec;
        if (len > max) {
            // Stored for a larger frame than this connection's: trim it again.
            link_ring_cursor_t at = *c;
            link_ring_cursor_read(r, &at, s->rec, sizeof(s->rec), NULL);
            len = s->refit != NULL ? s->refit(s->rec, len, max, s->fit) : 0;
            data = s->fit;
            if (len == 0) {
                // Cannot happen at MTU 185 or more (the worst case fits).
                if (started) {
                    break;  // the next frame starts with it
                }
                s->dropped++;
                step(s, c, acked);
                if (++skips >= LINK_STREAM_MAX_SKIPS) {
                    break;
                }
                continue;
            }
        }
        if (!started) {
            link_batch_init(&b, buf, payload, 0, synced);
            if (acked) {
                link_batch_set_rseq(&b, c->rseq, backlog);
            }
            s->pend_first = c->rseq;
            s->pend_at = *c;
            started = true;
        }
        if (!link_batch_can_add(&b, len)) {
            break;
        }
        if (data == s->rec) {
            link_ring_cursor_t at = *c;
            link_ring_cursor_read(r, &at, s->rec, sizeof(s->rec), NULL);
        }
        link_batch_add(&b, data, len);
        step(s, c, acked);
    }
    if (!started) {
        return 0;
    }
    if (acked && !backlog && s->live.rseq < link_ring_next_rseq(r)) {
        s->live_since_ms = now_ms;  // the rest waited less than this
    }
    s->pend = true;
    s->pend_acked = acked;
    s->pend_backlog = backlog;
    s->pend_count = (uint32_t)b.count;
    *count = b.count;
    return link_batch_finish(&b);
}

bool link_stream_pending_for(const link_stream_t *s, uint16_t conn)
{
    return s->pend && (!s->pend_acked || link_stream_acked(s, conn));
}

uint32_t link_stream_sent(link_stream_t *s)
{
    if (!s->pend) {
        return 0;
    }
    s->pend = false;
    return s->pend_count;
}

void link_stream_give_up(link_stream_t *s)
{
    if (!s->pend) {
        return;
    }
    s->pend = false;
    if (!s->pend_acked) {
        s->dropped += s->pend_count;
        return;
    }
    if (s->session && s->acked) {
        // Send them again; fix_cursors moves the cursor up past any of them
        // the ring evicts meanwhile.
        link_ring_cursor_t *c = s->pend_backlog ? &s->bl : &s->live;
        if (s->pend_first < c->rseq) {
            *c = s->pend_at;
        }
    }
}

// ---------------------------------------------------------------------------
// Acks and the reported numbers

uint32_t link_stream_ack(link_stream_t *s, uint16_t conn, uint32_t stream_id, uint32_t through_rseq,
                         uint32_t max)
{
    if (!link_stream_acked(s, conn) || stream_id != link_stream_id(s)) {
        return 0;
    }
    // Sent or not: an ack past what was sent is the phone's Skip, which
    // discards the rest on purpose (protocol.md section 8). The cursors
    // follow the tail on their next use.
    uint32_t limit = link_ring_next_rseq(s->ring) - 1;
    uint32_t freed = link_ring_free_through(s->ring, through_rseq < limit ? through_rseq : limit, max);
    fix_cursors(s);
    return freed;
}

uint32_t link_stream_first_available(const link_stream_t *s)
{
    uint32_t tail = s->ring->tail_rseq;
    return s->pend && s->pend_acked && s->pend_first < tail ? s->pend_first : tail;
}

size_t link_stream_unsent_bytes(link_stream_t *s)
{
    link_ring_t *r = s->ring;
    if (!s->session || !s->acked) {
        return r->used - (size_t)r->entries * LINK_RING_ENTRY_HEADER;
    }
    fix_cursors(s);
    link_ring_cursor_t head;
    link_ring_cursor_head(r, &head);
    size_t n = bytes_between(r, &s->live, &head);
    if (s->bl.rseq < s->live_start) {
        n += bytes_between(r, &s->bl, &s->lstart);
    }
    return n;
}

bool link_stream_all_sent(link_stream_t *s)
{
    if (!s->session || !s->acked) {
        return s->ring->entries == 0;
    }
    fix_cursors(s);
    return backlog_pos(s) >= s->live_start && s->live.rseq >= link_ring_next_rseq(s->ring);
}
