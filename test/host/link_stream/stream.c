// The record stream (link_stream.h): the protocol.md section 8 worked example
// against the 1.1 fixtures, acks, resume points, protocol 1.0 behavior, give
// ups, the live hold, a full ring, no_evict, the rseq restart and re-trims.

#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "ns_board.pb.h"
#include "pb_decode.h"
#include "pb_encode.h"

extern const char *g_fixtures;

#define CONN 7
#define OTHER 8

static link_ring_t s_ring;
static link_stream_t s_st;
static uint8_t s_frame[LINK_FRAME_MAX];
static uint8_t s_rec[LINK_FRAME_MAX];

static void setup(size_t cap)
{
    static uint8_t *mem;
    free(mem);
    mem = malloc(cap);
    link_ring_init(&s_ring, mem, cap);
    test_random_reset(0);
    link_stream_init(&s_st, &s_ring, test_random, test_refit);
}

static void store(uint32_t id, bool synced, uint64_t now)
{
    size_t n = test_record(id, id % 33, s_rec);
    CHECK_EQ(link_stream_store(&s_st, synced ? LINK_TAG_SYNCED : 0, s_rec, n, false, now), LINK_STORE_OK);
}

static size_t load_fixture(const char *name, uint8_t *buf, size_t cap)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/proto/%s.bin", g_fixtures, name);
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        fprintf(stderr, "missing fixture %s\n", path);
        g_failures++;
        return 0;
    }
    size_t n = fread(buf, 1, cap, f);
    fclose(f);
    return n;
}

// The records of a RecordBatch fixture, each encoded as a Record.
static int fixture_records(const char *name, uint8_t out[][LINK_FRAME_MAX], size_t *lens, uint8_t *raw,
                           size_t *raw_len)
{
    static ns_board_v1_RecordBatch b;
    *raw_len = load_fixture(name, raw, LINK_FRAME_MAX);
    pb_istream_t is = pb_istream_from_buffer(raw, *raw_len);
    CHECK(pb_decode(&is, ns_board_v1_RecordBatch_fields, &b));
    for (int i = 0; i < b.records_count; i++) {
        pb_ostream_t os = pb_ostream_from_buffer(out[i], LINK_FRAME_MAX);
        CHECK(pb_encode(&os, ns_board_v1_Record_fields, &b.records[i]));
        lens[i] = os.bytes_written;
    }
    return b.records_count;
}

static size_t build(uint16_t conn, size_t payload, uint64_t now, test_batch_t *b)
{
    int count = 0;
    size_t len = link_stream_build(&s_st, conn, s_frame, payload, now, &count);
    if (len > 0) {
        CHECK(test_decode_batch(s_frame, len, b));
        CHECK_EQ(b->count, count);
    } else {
        memset(b, 0, sizeof(*b));
    }
    return len;
}

// docs/protocol.md section 8, "Example", with the fixtures' records: the
// board builds the fixture batches byte for byte.
static void test_worked_example(void)
{
    setup(256 * 1024);
    CHECK_EQ(link_stream_id(&s_st), 0x5EED1234);  // the zero draw is skipped
    static uint8_t bl_recs[12][LINK_FRAME_MAX], live_recs[12][LINK_FRAME_MAX];
    static uint8_t bl_raw[LINK_FRAME_MAX], live_raw[LINK_FRAME_MAX];
    size_t bl_lens[12], live_lens[12], bl_raw_len, live_raw_len;
    CHECK_EQ(fixture_records("record_batch_backlog", bl_recs, bl_lens, bl_raw, &bl_raw_len), 2);
    CHECK_EQ(fixture_records("record_batch_live", live_recs, live_lens, live_raw, &live_raw_len), 1);

    // Stored up to 1399; 1001 and 1002 are the fixture's records, 1003 is
    // not synced, so the first backlog batch ends after 1002.
    for (uint32_t rseq = 1; rseq <= 1399; rseq++) {
        if (rseq == 1001 || rseq == 1002) {
            int i = (int)(rseq - 1001);
            CHECK_EQ(link_stream_store(&s_st, LINK_TAG_SYNCED, bl_recs[i], bl_lens[i], false, 0), LINK_STORE_OK);
        } else {
            store(rseq, rseq != 1003, 0);
        }
    }
    // The ring dropped everything below 950 while the phone was away.
    CHECK_EQ(link_ring_free_through(&s_ring, 949, UINT32_MAX), 949);

    link_resume_t res;
    link_stream_begin(&s_st, CONN, true, 0x5EED1234, 1001, 1000, &res);
    CHECK(!link_stream_seek(&s_st, 1));  // 950 to 1001 takes more than one step
    while (!link_stream_seek(&s_st, 8)) {
    }
    CHECK_EQ(res.resume_rseq, 1001);
    CHECK_EQ(res.first_available_rseq, 950);
    CHECK_EQ(res.next_rseq, 1400);

    // A live record arrives; held up to 100 ms while backlog goes out.
    CHECK_EQ(link_stream_store(&s_st, LINK_TAG_SYNCED, live_recs[0], live_lens[0], false, 1000), LINK_STORE_OK);
    test_batch_t b;
    size_t len = build(CONN, 514, 1050, &b);
    CHECK(b.backlog && b.first_rseq == 1001 && b.count == 2 && b.time_synced);
    CHECK(b.batch_len == bl_raw_len && memcmp(b.batch, bl_raw, bl_raw_len) == 0);
    CHECK(len > 0 && link_stream_pending_for(&s_st, CONN) && !link_stream_pending_for(&s_st, OTHER));
    CHECK_EQ(link_stream_build(&s_st, CONN, s_frame, 514, 1050, &(int){0}), 0);  // one pending at a time
    CHECK_EQ(link_stream_sent(&s_st), 2);
    // Its 100 ms are up: the live batch goes first.
    build(CONN, 514, 1100, &b);
    CHECK(!b.backlog && b.first_rseq == 1400 && b.count == 1);
    CHECK(b.batch_len == live_raw_len && memcmp(b.batch, live_raw, live_raw_len) == 0);
    link_stream_sent(&s_st);

    // Backlog up to 1012 at least; the ack through 1012 frees 950 to 1012.
    while (s_st.bl.rseq <= 1012) {
        CHECK(build(CONN, 514, 1100, &b) > 0 && b.backlog);
        link_stream_sent(&s_st);
    }
    CHECK_EQ(link_stream_ack(&s_st, CONN, 0x5EED1234, 1012, UINT32_MAX), 1012 - 950 + 1);
    for (uint32_t rseq = 1401; rseq <= 1419; rseq++) {
        store(rseq, true, 1200);
    }
    CHECK_EQ(link_stream_first_available(&s_st), 1013);
    CHECK_EQ(link_ring_next_rseq(&s_ring), 1420);

    // Another stream, another connection: ignored.
    CHECK_EQ(link_stream_ack(&s_st, CONN, 0x5EED1235, 1300, UINT32_MAX), 0);
    CHECK_EQ(link_stream_ack(&s_st, OTHER, 0x5EED1234, 1300, UINT32_MAX), 0);
    // Skip: an ack through next_rseq - 1 frees unsent backlog and live
    // records too, in steps, and leaves nothing to send. A frame pending
    // meanwhile still goes out (the phone drops it as already acked).
    CHECK(s_st.bl.rseq < 1399 && !link_stream_all_sent(&s_st));
    // In flight: a live frame (live first) while backlog below 1399 and
    // later live records are still unsent.
    CHECK(build(CONN, 514, 1300, &b) > 0 && !b.backlog && b.first_rseq == 1401);
    CHECK(b.count < 19 && link_stream_unsent_bytes(&s_st) > 0);
    CHECK_EQ(link_stream_ack(&s_st, CONN, 0x5EED1234, 5000, 100), 100);  // capped at next_rseq - 1
    link_stream_ack(&s_st, CONN, 0x5EED1234, 5000, UINT32_MAX);
    CHECK(s_ring.entries == 0 && link_ring_next_rseq(&s_ring) == 1420);
    CHECK_EQ(link_stream_sent(&s_st), b.count);
    CHECK(link_stream_all_sent(&s_st) && link_stream_unsent_bytes(&s_st) == 0);
    CHECK_EQ(link_stream_first_available(&s_st), 1420);
    CHECK_EQ(build(CONN, 514, 1300, &b), 0);
    // New records after the Skip go out live, numbered on.
    store(1420, true, 1400);
    build(CONN, 514, 1500, &b);
    CHECK(!b.backlog && b.first_rseq == 1420 && b.count == 1);
    link_stream_give_up(&s_st);  // and come back after a give-up
    build(CONN, 514, 1600, &b);
    CHECK(!b.backlog && b.first_rseq == 1420 && b.count == 1);
}

// HelloResult resume points (protocol.md section 8, "Resuming").
static void test_resume_points(void)
{
    setup(64 * 1024);
    for (uint32_t i = 1; i <= 300; i++) {
        store(i, true, 0);
    }
    link_ring_free_through(&s_ring, 99, UINT32_MAX);  // stored: 100 to 300
    uint32_t id = link_stream_id(&s_st);
    const struct {
        bool acked;
        uint32_t stream, from, want;
    } cases[] = {
        {true, id, 150, 150},   // same stream: its resume point
        {true, id, 50, 100},    // below the oldest stored: raised (the phone counts 50 to 99)
        {true, id, 999, 301},   // past the newest: capped at next_rseq
        {true, id, 0, 100},     // 0: everything stored
        {true, 0, 0, 100},      // nothing saved
        {true, id + 1, 150, 100},  // another stream (the board restarted): everything
        {false, id, 150, 100},  // no acked delivery
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        link_resume_t res;
        link_stream_begin(&s_st, CONN, cases[i].acked, cases[i].stream, cases[i].from, 0, &res);
        while (!link_stream_seek(&s_st, 7)) {
        }
        CHECK_EQ(res.resume_rseq, cases[i].want);
        CHECK(res.first_available_rseq == 100 && res.next_rseq == 301);
        if (cases[i].acked) {
            // The first backlog batch starts at the resume point.
            test_batch_t b;
            size_t len = build(CONN, 514, 0, &b);
            CHECK(cases[i].want == 301 ? len == 0 : (b.backlog && b.first_rseq == cases[i].want));
            link_stream_give_up(&s_st);
        }
    }
}

// No records_ack: exactly protocol 1.0. Oldest first, no rseq fields, each
// record leaves the ring when it is built, a give-up counts as dropped, acks
// are ignored.
static void test_protocol_10(void)
{
    setup(64 * 1024);
    for (uint32_t i = 1; i <= 40; i++) {
        store(i, true, 0);
    }
    link_resume_t res;
    link_stream_begin(&s_st, CONN, false, 0, 0, 0, &res);
    CHECK_EQ(link_stream_unsent_bytes(&s_st), s_ring.used - 40 * LINK_RING_ENTRY_HEADER);

    // The frame equals one built from the same records with no rseq fields.
    link_ring_cursor_t c;
    link_ring_cursor_tail(&s_ring, &c);
    static uint8_t want[LINK_FRAME_MAX];
    link_batch_t wb;
    link_batch_init(&wb, want, 182, 0, true);
    uint8_t rec[LINK_FRAME_MAX];
    for (;;) {
        link_ring_cursor_t at = c;
        size_t n = link_ring_cursor_read(&s_ring, &at, rec, sizeof(rec), NULL);
        if (!link_batch_add(&wb, rec, n)) {
            break;
        }
        c = at;
    }
    size_t want_len = link_batch_finish(&wb);
    test_batch_t b;
    size_t len = build(CONN, 182, 0, &b);
    CHECK(len == want_len && memcmp(s_frame, want, len) == 0);
    CHECK(b.first_rseq == 0 && !b.backlog && b.count == wb.count);
    // Gone from the ring at once. A 1.0 frame's records are not stored any
    // more, so first_available does not count them.
    CHECK_EQ(s_ring.tail_rseq, 1 + (uint32_t)b.count);
    CHECK_EQ(link_stream_first_available(&s_st), s_ring.tail_rseq);
    CHECK(link_stream_pending_for(&s_st, CONN) && link_stream_pending_for(&s_st, OTHER));
    CHECK_EQ(link_stream_sent(&s_st), b.count);
    CHECK_EQ(link_stream_first_available(&s_st), s_ring.tail_rseq);

    // Acks do nothing; a give-up counts its records as dropped.
    CHECK_EQ(link_stream_ack(&s_st, CONN, link_stream_id(&s_st), 40, UINT32_MAX), 0);
    uint32_t tail = s_ring.tail_rseq;
    build(CONN, 182, 0, &b);
    CHECK_EQ(b.first_rseq, 0);
    link_stream_give_up(&s_st);
    CHECK(s_st.dropped == (uint32_t)b.count && s_ring.tail_rseq == tail + (uint32_t)b.count);

    // A disconnect keeps a pending 1.0 frame for the next 1.0 session.
    build(CONN, 182, 0, &b);
    link_stream_end(&s_st, CONN);
    link_stream_begin(&s_st, OTHER, false, 0, 0, 0, &res);
    CHECK(link_stream_pending_for(&s_st, OTHER));
    // An acked session cannot number it: dropped and counted.
    uint32_t dropped = s_st.dropped;
    link_stream_begin(&s_st, OTHER, true, 0, 0, 0, &res);
    CHECK(!link_stream_pending_for(&s_st, OTHER) && s_st.dropped == dropped + (uint32_t)b.count);
    CHECK_EQ(res.first_available_rseq, s_ring.tail_rseq);
    // Everything left goes out, oldest first, in an acked session now.
    uint32_t expect = res.resume_rseq;
    while (build(OTHER, 182, 0, &b) > 0) {
        CHECK(b.backlog && b.first_rseq == expect);
        expect += (uint32_t)b.count;
        link_stream_sent(&s_st);
    }
    CHECK_EQ(expect, 41);
}

// Acked: a frame given up is sent again; a disconnect forgets the pending
// frame and the next Hello resumes from the phone's point.
static void test_acked_give_up(void)
{
    setup(64 * 1024);
    for (uint32_t i = 1; i <= 50; i++) {
        store(i, true, 0);
    }
    link_resume_t res;
    link_stream_begin(&s_st, CONN, true, 0, 0, 0, &res);
    test_batch_t b, again;
    build(CONN, 182, 0, &b);
    CHECK(b.backlog && b.first_rseq == 1 && s_ring.entries == 50);
    link_stream_give_up(&s_st);
    build(CONN, 182, 0, &again);
    CHECK(again.first_rseq == 1 && again.count == b.count && s_st.dropped == 0);
    link_stream_sent(&s_st);

    // Live: same.
    store(51, true, 0);
    store(52, true, 0);
    while (build(CONN, 182, 500, &b) > 0 && b.backlog) {
        link_stream_sent(&s_st);
    }
    CHECK(!b.backlog && b.first_rseq == 51 && b.count == 2);
    link_stream_give_up(&s_st);
    build(CONN, 182, 500, &b);
    CHECK(!b.backlog && b.first_rseq == 51 && b.count == 2);

    // A frame for another connection's acked session is not sent there.
    CHECK(!link_stream_pending_for(&s_st, OTHER));
    // A second phone without acks does not take the acked session away.
    link_stream_begin(&s_st, OTHER, false, 0, 0, 500, &res);
    CHECK(link_stream_acked(&s_st, CONN) && !link_stream_acked(&s_st, OTHER));
    CHECK(link_stream_pending_for(&s_st, CONN));
    // Disconnect: forgotten, its records stay.
    link_stream_end(&s_st, CONN);
    CHECK(!link_stream_pending_for(&s_st, CONN) && s_ring.entries == 52);
    link_stream_begin(&s_st, CONN, true, link_stream_id(&s_st), 20, 0, &res);
    CHECK(res.resume_rseq == 20 && res.next_rseq == 53);
    build(CONN, 182, 0, &b);
    CHECK(b.backlog && b.first_rseq == 20);
}

// Live first: live records go out before the backlog once a frame's worth
// (12 records) or 100 ms has gathered; with no backlog, at once.
static void test_live_hold(void)
{
    setup(64 * 1024);
    for (uint32_t i = 1; i <= 100; i++) {
        store(i, true, 0);
    }
    link_resume_t res;
    link_stream_begin(&s_st, CONN, true, 0, 0, 1000, &res);
    test_batch_t b;
    store(101, true, 1000);
    build(CONN, 514, 1099, &b);
    CHECK(b.backlog);
    link_stream_sent(&s_st);
    for (uint32_t i = 102; i <= 112; i++) {
        store(i, true, 1099);
    }
    build(CONN, 514, 1099, &b);  // 12 live records waiting: a full batch
    CHECK(!b.backlog && b.first_rseq == 101 && b.count == 12);
    link_stream_sent(&s_st);
    while (build(CONN, 514, 1099, &b) > 0) {
        CHECK(b.backlog);
        link_stream_sent(&s_st);
    }
    // No backlog left: a single live record goes at once.
    store(113, true, 1100);
    build(CONN, 514, 1100, &b);
    CHECK(!b.backlog && b.first_rseq == 113 && b.count == 1);
    link_stream_sent(&s_st);
    // Every backlog rseq was below every live one.
    CHECK(link_stream_all_sent(&s_st));
}

// A full ring while a phone is connected: the oldest records go, acked or
// not, and the cursors follow; the phone sees the gap in first_available.
static void test_full_ring_acked(void)
{
    setup(2048);
    link_resume_t res;
    link_stream_begin(&s_st, CONN, true, 0, 0, 0, &res);
    for (uint32_t i = 1; i <= 400; i++) {
        store(i, true, 0);
    }
    CHECK(s_ring.dropped > 0 && s_st.unnumbered == 0);
    uint32_t first = link_stream_first_available(&s_st);
    CHECK_EQ(first, 1 + s_ring.dropped);
    test_batch_t b;
    build(CONN, 182, 1000, &b);
    CHECK(!b.backlog && b.first_rseq == first);
    // Evicted while the frame waits: Status keeps first_available at it.
    for (uint32_t i = 401; i <= 500; i++) {
        store(i, true, 0);
    }
    CHECK(s_ring.tail_rseq > b.first_rseq && link_stream_first_available(&s_st) == b.first_rseq);
    link_stream_sent(&s_st);
    CHECK_EQ(link_stream_first_available(&s_st), s_ring.tail_rseq);
    // The next frame starts at the oldest stored record.
    build(CONN, 182, 1000, &b);
    CHECK_EQ(b.first_rseq, s_ring.tail_rseq);
}

// no_evict (orphan policy): the new record is dropped, the stored ones stay.
static void test_no_evict(void)
{
    setup(1024);
    uint32_t i = 1;
    for (;; i++) {
        size_t n = test_record(i, 20, s_rec);
        if (!link_ring_has_room(&s_ring, n)) {
            break;
        }
        CHECK_EQ(link_stream_store(&s_st, 0, s_rec, n, true, 0), LINK_STORE_OK);
    }
    uint32_t stored = s_ring.entries;
    size_t n = test_record(i, 20, s_rec);
    CHECK_EQ(link_stream_store(&s_st, 0, s_rec, n, true, 0), LINK_STORE_FULL);
    CHECK(s_ring.entries == stored && s_ring.dropped == 0 && s_st.dropped == 1 && s_st.unnumbered == 1);
    CHECK_EQ(link_stream_store(&s_st, 0, s_rec, n, false, 0), LINK_STORE_OK);  // with a phone: evicts
    CHECK(s_ring.dropped >= 1 && s_st.unnumbered == 1);
    // Too large for the ring at all: dropped with no rseq, counted by the ring.
    static uint8_t big[2048];
    CHECK_EQ(link_stream_store(&s_st, 0, big, 1500, false, 0), LINK_STORE_TOO_LARGE);
    CHECK_EQ(s_st.unnumbered, 2);
}

// Before rseq would pass 0xFFFFFFFF: a new stream from 1, old records counted.
static void test_rseq_restart(void)
{
    setup(64 * 1024);
    CHECK_EQ(s_st.stream_id, 0);  // not drawn until a phone needs it
    link_resume_t res;
    link_stream_begin(&s_st, CONN, true, 0, 0, 0, &res);
    uint32_t id = s_st.stream_id;  // drawn at the first Hello
    CHECK(id != 0 && id == link_stream_id(&s_st));
    link_ring_restart(&s_ring, UINT32_MAX - 3);
    link_ring_cursor_tail(&s_ring, &s_st.live);
    link_ring_cursor_tail(&s_ring, &s_st.bl);
    s_st.lstart = s_st.live;
    s_st.live_start = s_st.resume = UINT32_MAX - 3;
    for (int i = 0; i < 3; i++) {
        store(1, true, 0);
    }
    CHECK(link_ring_next_rseq(&s_ring) == UINT32_MAX && link_stream_id(&s_st) == id);
    test_batch_t b;
    build(CONN, 514, 1000, &b);
    CHECK(b.first_rseq == UINT32_MAX - 3 && b.count == 3);
    store(2, true, 0);  // the restart drops the 3 and forgets the frame
    uint32_t id2 = link_stream_id(&s_st);
    CHECK(id2 != id && id2 != 0);
    CHECK(s_ring.tail_rseq == 1 && s_ring.entries == 1 && s_ring.dropped == 3);
    CHECK(!link_stream_pending_for(&s_st, CONN));
    // The new stream's records wait for a Status that carries its id.
    CHECK_EQ(build(CONN, 514, 1000, &b), 0);
    link_stream_announced(&s_st, id);  // a Status filled before the restart
    CHECK_EQ(build(CONN, 514, 1000, &b), 0);
    link_stream_announced(&s_st, id2);
    build(CONN, 514, 1000, &b);
    CHECK(!b.backlog && b.first_rseq == 1 && b.count == 1);

    // Without acked delivery nothing waits, as in protocol 1.0.
    setup(64 * 1024);
    link_stream_begin(&s_st, CONN, false, 0, 0, 0, &res);
    link_ring_restart(&s_ring, UINT32_MAX - 1);
    store(1, true, 0);
    store(2, true, 0);  // the restart
    CHECK(s_st.announce && s_ring.entries == 1);
    CHECK(build(CONN, 514, 1000, &b) > 0 && b.count == 1);
}

// A record stored for a larger frame is trimmed again, not dropped.
static void test_retrim(void)
{
    for (int acked = 0; acked < 2; acked++) {
        setup(64 * 1024);
        ns_board_v1_Record r = ns_board_v1_Record_init_zero;
        r.which_kind = ns_board_v1_Record_ap_tag;
        ns_board_v1_ApObservation *ap = &r.kind.ap;
        ap->board_time_ms = 1;
        ap->ssid.size = 32;
        memset(ap->ssid.bytes, 'S', 32);
        ap->pairwise_ciphers_count = 8;
        ap->akm_suites_count = 8;
        for (int i = 0; i < 8; i++) {
            ap->pairwise_ciphers[i] = UINT32_MAX;
            ap->akm_suites[i] = UINT32_MAX;
        }
        ap->supported_rates.size = 16;
        ap->extended_supported_rates.size = 32;
        ap->has_station_count = true;
        ap->station_count = 0xFFFF;
        pb_ostream_t os = pb_ostream_from_buffer(s_rec, sizeof(s_rec));
        CHECK(pb_encode(&os, ns_board_v1_Record_fields, &r));
        CHECK(os.bytes_written > link_batch_max_record(182));
        CHECK(os.bytes_written <= link_batch_max_record(495));  // stored at MTU 517
        link_stream_store(&s_st, LINK_TAG_SYNCED, s_rec, os.bytes_written, false, 0);
        store(2, true, 0);
        link_resume_t res;
        link_stream_begin(&s_st, CONN, acked != 0, 0, 0, 0, &res);
        test_batch_t b;
        size_t len = build(CONN, 182, 0, &b);
        CHECK(len > 0 && len <= 182 && b.count >= 1 && s_st.dropped == 0);
        CHECK_EQ(b.first_rseq, acked ? 1u : 0u);
        static ns_board_v1_RecordBatch rb;
        pb_istream_t is = pb_istream_from_buffer(b.batch, b.batch_len);
        CHECK(pb_decode(&is, ns_board_v1_RecordBatch_fields, &rb));
        CHECK(rb.records[0].kind.ap.detail_trimmed && rb.records[0].kind.ap.ssid.size == 32);
    }
}

// A protocol 1.0 connection never takes records out of the ring while
// another connection holds an acked session (they are not acked yet); after
// that session ends it drains as in 1.0.
static void test_v10_beside_acked(void)
{
    setup(64 * 1024);
    for (uint32_t i = 1; i <= 30; i++) {
        store(i, true, 0);
    }
    link_resume_t res;
    link_stream_begin(&s_st, CONN, true, 0, 0, 0, &res);
    while (!link_stream_seek(&s_st, 64)) {
    }
    link_stream_begin(&s_st, OTHER, false, 0, 0, 0, &res);  // keeps the acked session
    CHECK(link_stream_acked(&s_st, CONN) && !link_stream_acked(&s_st, OTHER));
    test_batch_t b;
    CHECK_EQ(build(OTHER, 514, 1000, &b), 0);
    CHECK(s_ring.entries == 30 && s_ring.tail_rseq == 1 && !s_st.pend);
    // The acked phone still gets them, and they stay stored until acked.
    CHECK(build(CONN, 514, 1000, &b) > 0 && b.count > 0);
    CHECK_EQ(s_ring.entries, 30);
    link_stream_sent(&s_st);

    // The acked phone leaves: the 1.0 connection is served, and records
    // leave the ring once built, as in protocol 1.0.
    link_stream_end(&s_st, CONN);
    link_stream_begin(&s_st, OTHER, false, 0, 0, 0, &res);
    while (!link_stream_seek(&s_st, 64)) {
    }
    CHECK(build(OTHER, 514, 1000, &b) > 0 && b.count > 0);
    CHECK_EQ(s_ring.tail_rseq, 1 + (uint32_t)b.count);
}

void test_stream(void)
{
    test_worked_example();
    test_resume_points();
    test_protocol_10();
    test_acked_give_up();
    test_live_hold();
    test_full_ring_acked();
    test_no_evict();
    test_rseq_restart();
    test_retrim();
    test_v10_beside_acked();
}
