// The numbered ring and its cursors (link_ring.h).

#include <stdlib.h>
#include <string.h>

#include "check.h"

static void fill(uint8_t *p, size_t n, uint32_t id)
{
    for (size_t i = 0; i < n; i++) {
        p[i] = (uint8_t)(id * 31 + i);
    }
}

static void test_numbering(void)
{
    uint8_t mem[64];
    link_ring_t r;
    link_ring_init(&r, mem, sizeof(mem));
    uint8_t in[32], out[32], tag;
    CHECK_EQ(r.tail_rseq, 1);
    CHECK_EQ(link_ring_next_rseq(&r), 1);

    // Three entries of 3 + 10 bytes: rseq 1, 2, 3.
    for (uint32_t id = 1; id <= 3; id++) {
        fill(in, 10, id);
        CHECK_EQ(link_ring_push(&r, (uint8_t)id, in, 10), 0);
    }
    CHECK_EQ(link_ring_next_rseq(&r), 4);
    CHECK(link_ring_has_room(&r, 64 - 39 - 3) && !link_ring_has_room(&r, 64 - 39 - 2));

    // A cursor reads without removing.
    link_ring_cursor_t c;
    link_ring_cursor_tail(&r, &c);
    CHECK_EQ(c.rseq, 1);
    CHECK_EQ(link_ring_bytes_before(&r, &c), 0);
    CHECK_EQ(link_ring_cursor_read(&r, &c, out, sizeof(out), &tag), 10);
    CHECK(tag == 1 && c.rseq == 2 && r.entries == 3);
    CHECK_EQ(link_ring_bytes_before(&r, &c), 13);
    CHECK(link_ring_cursor_skip(&r, &c) && c.rseq == 3);
    CHECK_EQ(link_ring_cursor_read(&r, &c, out, 9, &tag), 0);  // too small: stays
    CHECK_EQ(link_ring_cursor_read(&r, &c, out, sizeof(out), &tag), 10);
    fill(in, 10, 3);
    CHECK(tag == 3 && memcmp(in, out, 10) == 0);
    CHECK(c.rseq == 4 && !link_ring_cursor_skip(&r, &c));
    CHECK_EQ(link_ring_bytes_before(&r, &c), 39);

    // Freeing through rseq 2 removes two; numbering continues.
    CHECK_EQ(link_ring_free_through(&r, 2, 100), 2);
    CHECK(r.tail_rseq == 3 && r.entries == 1 && r.dropped == 0);
    CHECK_EQ(link_ring_free_through(&r, 2, 100), 0);
    // A cursor below the tail moves up to it.
    link_ring_cursor_t old = {.off = 0, .rseq = 1};
    link_ring_cursor_fix(&r, &old);
    CHECK(old.rseq == 3 && old.off == r.tail);
    // Pushing until it evicts: rseq 3 goes, the cursor at the head stays valid.
    link_ring_cursor_t head;
    link_ring_cursor_head(&r, &head);
    CHECK_EQ(head.rseq, 4);
    for (uint32_t id = 4; id <= 7; id++) {
        fill(in, 10, id);
        link_ring_push(&r, (uint8_t)id, in, 10);
    }
    CHECK(r.tail_rseq == 4 && r.entries == 4 && r.dropped == 1 && r.used == 52);
    CHECK_EQ(link_ring_cursor_read(&r, &head, out, sizeof(out), &tag), 10);
    fill(in, 10, 4);
    CHECK(tag == 4 && memcmp(in, out, 10) == 0);

    // Exactly full: head == tail, yet bytes_before tells the ends apart.
    link_ring_clear(&r);
    CHECK(r.tail_rseq == 8 && r.entries == 0);
    for (uint32_t id = 0; id < 4; id++) {
        CHECK_EQ(link_ring_push(&r, 0, in, 13), 0);
    }
    CHECK(r.used == 64 && r.head == r.tail);
    link_ring_cursor_head(&r, &head);
    link_ring_cursor_tail(&r, &c);
    CHECK_EQ(link_ring_bytes_before(&r, &head), 64);
    CHECK_EQ(link_ring_bytes_before(&r, &c), 0);
    CHECK(!link_ring_has_room(&r, 1));

    link_ring_restart(&r, 1);
    CHECK(r.tail_rseq == 1 && r.entries == 0 && r.used == 0);
}

// Random pushes, frees and reads at two cursors against a reference model,
// with entries that wrap the end of the buffer. The ring is read the way the
// stream reads it: cursors are fixed before use.
static void test_model(size_t cap, int steps)
{
    uint8_t *mem = malloc(cap);
    link_ring_t r;
    link_ring_init(&r, mem, cap);
    enum { MODEL = 1 << 16 };
    static size_t lens[MODEL];
    uint32_t tail = 1, next = 1;  // model numbering
    size_t used = 0;
    uint32_t dropped = 0;
    link_ring_cursor_t cur[2];
    link_ring_cursor_tail(&r, &cur[0]);
    link_ring_cursor_tail(&r, &cur[1]);
    uint32_t rng = 777;
    uint8_t in[600], out[600], expect[600], tag;
    size_t max_len = cap / 8 < 500 ? cap / 8 : 500;
    for (int i = 0; i < steps; i++) {
        rng = rng * 1103515245u + 12345u;
        unsigned op = (rng >> 16) % 100;
        if (op < 55) {
            size_t len = 1 + (rng >> 4) % max_len;
            fill(in, len, next);
            while (cap - used < LINK_RING_ENTRY_HEADER + len) {
                used -= LINK_RING_ENTRY_HEADER + lens[tail % MODEL];
                tail++;
                dropped++;
            }
            lens[next % MODEL] = len;
            next++;
            used += LINK_RING_ENTRY_HEADER + len;
            link_ring_push(&r, (uint8_t)(next - 1), in, len);
        } else if (op < 65) {
            uint32_t through = tail + (rng >> 8) % 8;
            uint32_t max = 1 + (rng >> 12) % 4;
            uint32_t n = 0;
            while (n < max && tail < next && tail <= through) {
                used -= LINK_RING_ENTRY_HEADER + lens[tail % MODEL];
                tail++;
                n++;
            }
            CHECK_EQ(link_ring_free_through(&r, through, max), n);
        } else {
            link_ring_cursor_t *c = &cur[op & 1];
            link_ring_cursor_fix(&r, c);
            uint32_t want = c->rseq;
            size_t n = link_ring_cursor_read(&r, c, out, sizeof(out), &tag);
            if (want >= next) {
                CHECK_EQ(n, 0);
            } else {
                fill(expect, lens[want % MODEL], want);
                CHECK(n == lens[want % MODEL] && tag == (uint8_t)want && memcmp(out, expect, n) == 0);
                CHECK_EQ(c->rseq, want + 1);
            }
            link_ring_cursor_t t;
            link_ring_cursor_tail(&r, &t);
            size_t before = 0;
            for (uint32_t k = tail; k < c->rseq; k++) {
                before += LINK_RING_ENTRY_HEADER + lens[k % MODEL];
            }
            CHECK_EQ(link_ring_bytes_before(&r, c), before);
        }
        if (r.used != used || r.tail_rseq != tail || link_ring_next_rseq(&r) != next || r.dropped != dropped) {
            fprintf(stderr, "ring model diverged at step %d (cap %zu)\n", i, cap);
            g_failures++;
            break;
        }
    }
    printf("  %-34s cap %7zu: %u stored, %u evicted\n", "ring cursors model", cap, next - 1, dropped);
    free(mem);
}

void test_ring(void)
{
    test_numbering();
    test_model(1000, 100000);
    test_model(24 * 1024, 100000);  // the internal RAM fallback size
}
