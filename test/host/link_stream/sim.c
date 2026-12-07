// A randomized board and phone (protocol.md section 8): records stored at
// random rates, frames built live first, sent, given up or held back, Status
// messages between them on the same ordered air, acks, and disconnects that
// lose what was in flight. The phone follows the "Phone state machine" of the
// contract. Checked: batch contents and time bases, the per-connection order
// guarantees, no record found after it was counted lost, every record ends
// up received or counted lost, the phone's loss never exceeds the ring's
// evictions, and no loss at all when the ring never overflows.

#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "ns_board.pb.h"
#include "pb_decode.h"

#define MAX_RSEQ (1u << 20)
#define AIR 64

typedef struct {
    bool status;
    uint32_t first;  // batch: first_rseq; status: first_available_rseq
    int count;
    bool backlog;
} air_t;

typedef struct {
    // board side
    link_ring_t ring;
    link_stream_t st;
    uint8_t *mem;
    uint32_t id_of[MAX_RSEQ];
    uint16_t len_of[MAX_RSEQ];
    bool synced_of[MAX_RSEQ];
    // air: notifications in the order the stack sends them
    air_t air[AIR];
    int air_n;
    // phone side
    bool received[MAX_RSEQ];
    bool lost_flag[MAX_RSEQ];
    uint32_t through;
    uint32_t lost;
    uint32_t stream;
    bool connected;
    uint16_t conn;
    uint32_t last_live_end, last_bl_end;  // per connection
    uint32_t max_backlog, min_live;
} sim_t;

static sim_t s;
static uint32_t s_rng;

static uint32_t rnd(uint32_t n)
{
    s_rng = s_rng * 1103515245u + 12345u;
    return (s_rng >> 8) % n;
}

static void absorb(void)
{
    while (s.received[s.through + 1] || s.lost_flag[s.through + 1]) {
        s.through++;
    }
}

static void phone_first_available(uint32_t fa)
{
    if (fa <= s.through + 1) {
        return;
    }
    for (uint32_t x = s.through + 1; x < fa; x++) {
        if (!s.received[x] && !s.lost_flag[x]) {
            s.lost++;
            s.lost_flag[x] = true;
        }
    }
    s.through = fa - 1;
    absorb();
}

static void phone_batch(const air_t *a)
{
    // Per connection: each kind increasing, backlog below live.
    if (a->backlog) {
        CHECK(a->first > s.last_bl_end || s.last_bl_end == 0);
        s.last_bl_end = a->first + (uint32_t)a->count - 1;
        if (s.last_bl_end > s.max_backlog) {
            s.max_backlog = s.last_bl_end;
        }
    } else {
        CHECK(a->first > s.last_live_end || s.last_live_end == 0);
        s.last_live_end = a->first + (uint32_t)a->count - 1;
        if (a->first < s.min_live) {
            s.min_live = a->first;
        }
    }
    CHECK(s.max_backlog == 0 || s.min_live == UINT32_MAX || s.max_backlog < s.min_live);
    for (uint32_t x = a->first; x < a->first + (uint32_t)a->count; x++) {
        if (s.lost_flag[x]) {
            fprintf(stderr, "rseq %u arrived after it was counted lost\n", (unsigned)x);
            g_failures++;
        }
        s.received[x] = true;
    }
    absorb();
}

static void deliver(int n)
{
    int i = 0;
    for (; i < n && i < s.air_n; i++) {
        if (s.air[i].status) {
            phone_first_available(s.air[i].first);
        } else {
            phone_batch(&s.air[i]);
        }
    }
    memmove(s.air, s.air + i, (size_t)(s.air_n - i) * sizeof(air_t));
    s.air_n -= i;
}

static void air_push(air_t a)
{
    if (s.air_n == AIR) {
        deliver(1);
    }
    s.air[s.air_n++] = a;
}

static void produce(uint32_t *id)
{
    static uint8_t rec[LINK_FRAME_MAX];
    static bool synced = true;
    if (rnd(500) == 0) {
        synced = !synced;  // time base changes now and then
    }
    size_t n = test_record(*id, rnd(33), rec);
    uint32_t rseq = link_ring_next_rseq(&s.ring);
    if (link_stream_store(&s.st, synced ? LINK_TAG_SYNCED : 0, rec, n, false, *id) == LINK_STORE_OK) {
        s.id_of[rseq] = *id;
        s.len_of[rseq] = (uint16_t)n;
        s.synced_of[rseq] = synced;
    }
    (*id)++;
}

// Builds and decodes one frame; checks its records against what was stored.
static bool board_build(uint64_t now, air_t *a)
{
    static uint8_t frame[LINK_FRAME_MAX];
    static const size_t payloads[] = {182, 244, 495};
    int count;
    size_t len = link_stream_build(&s.st, s.conn, frame, payloads[rnd(3)], now, &count);
    if (len == 0) {
        return false;
    }
    test_batch_t b;
    CHECK(test_decode_batch(frame, len, &b));
    CHECK(b.first_rseq != 0 && b.count == count);
    static ns_board_v1_RecordBatch rb;
    pb_istream_t is = pb_istream_from_buffer(b.batch, b.batch_len);
    CHECK(pb_decode(&is, ns_board_v1_RecordBatch_fields, &rb));
    for (int i = 0; i < rb.records_count; i++) {
        uint32_t rseq = b.first_rseq + (uint32_t)i;
        CHECK_EQ(rb.records[i].kind.ap.board_time_ms, s.id_of[rseq]);
        CHECK_EQ(s.synced_of[rseq], b.time_synced);
    }
    *a = (air_t){.first = b.first_rseq, .count = count, .backlog = b.backlog};
    return true;
}

static void connect(uint64_t now)
{
    s.conn = s.conn == 1 ? 2 : 1;
    link_resume_t res;
    link_stream_begin(&s.st, s.conn, true, s.stream, s.stream != 0 ? s.through + 1 : 0, now, &res);
    while (!link_stream_seek(&s.st, LINK_STREAM_SEEK_STEPS)) {
    }
    uint32_t id = link_stream_id(&s.st);
    if (s.stream == 0) {
        s.stream = id;  // nothing saved: no loss before this
        s.through = res.first_available_rseq - 1;
    }
    CHECK_EQ(id, s.stream);
    phone_first_available(res.first_available_rseq);
    CHECK(res.resume_rseq >= res.first_available_rseq && res.resume_rseq <= res.next_rseq);
    s.connected = true;
    s.last_live_end = s.last_bl_end = s.max_backlog = 0;
    s.min_live = UINT32_MAX;
}

static void disconnect(void)
{
    // In-flight notifications are lost with the link.
    s.air_n = rnd(2) ? 0 : s.air_n / 2;
    deliver(s.air_n);
    link_stream_end(&s.st, s.conn);
    s.connected = false;
}

// The unsent byte count against the stored lengths.
static void check_unsent(void)
{
    size_t got = link_stream_unsent_bytes(&s.st);  // fixes the cursors too
    uint32_t next = link_ring_next_rseq(&s.ring);
    size_t want = 0;
    for (uint32_t x = s.st.bl.rseq; x < s.st.live_start && x < next; x++) {
        want += s.len_of[x];
    }
    for (uint32_t x = s.st.live.rseq; x < next; x++) {
        want += s.len_of[x];
    }
    CHECK_EQ(got, want);
}

static void run(size_t cap, int steps, bool expect_no_loss)
{
    memset(&s, 0, sizeof(s));
    s.mem = malloc(cap);
    link_ring_init(&s.ring, s.mem, cap);
    test_random_reset(42);
    link_stream_init(&s.st, &s.ring, test_random, test_refit);
    uint32_t id = 1;
    uint64_t now = 0;
    int reconnects = 0;
    bool held = false;
    air_t held_frame = {0};
    connect(now);
    for (int i = 0; i < steps; i++) {
        now += rnd(20);
        unsigned burst = rnd(100) < 5 ? 40 : rnd(4);
        for (unsigned k = 0; k < burst; k++) {
            produce(&id);
        }
        if (!s.connected) {
            if (rnd(200) == 0) {
                connect(now);
                reconnects++;
            }
            continue;
        }
        // Like link_send.c: a frame the stack could not take yet is kept and
        // tried again; one the stream dropped (a new session) is forgotten.
        if (held && !link_stream_pending_for(&s.st, s.conn)) {
            held = false;
        }
        for (unsigned k = rnd(4); k > 0; k--) {
            air_t a = held_frame;
            if (!held && !board_build(now, &a)) {
                break;
            }
            held = false;
            unsigned fate = rnd(100);
            if (fate < 85) {
                link_stream_sent(&s.st);
                air_push(a);
            } else if (fate < 92) {
                link_stream_give_up(&s.st);
            } else {
                held = true;  // the stack is out of buffers: next step
                held_frame = a;
                break;
            }
        }
        if (rnd(10) == 0) {
            air_push((air_t){.status = true, .first = link_stream_first_available(&s.st)});
            check_unsent();
        }
        deliver((int)rnd(6));
        if (rnd(25) == 0 && s.through > 0) {
            link_stream_ack(&s.st, s.conn, s.stream, s.through, 1 + rnd(400));
        }
        if (rnd(400) == 0) {
            disconnect();
        }
    }
    // Drain: connect, stop producing, until the phone has everything.
    if (!s.connected) {
        connect(now);
    }
    if (held && link_stream_pending_for(&s.st, s.conn)) {
        link_stream_sent(&s.st);
        air_push(held_frame);
    }
    for (int guard = 0; guard < 1000000; guard++) {
        now += 10;
        air_t a;
        if (board_build(now, &a)) {
            link_stream_sent(&s.st);
            air_push(a);
        }
        air_push((air_t){.status = true, .first = link_stream_first_available(&s.st)});
        deliver(AIR);
        link_stream_ack(&s.st, s.conn, s.stream, s.through, UINT32_MAX);
        if (link_stream_all_sent(&s.st) && s.through == link_ring_next_rseq(&s.ring) - 1) {
            break;
        }
    }
    uint32_t next = link_ring_next_rseq(&s.ring);
    CHECK_EQ(s.through, next - 1);
    CHECK_EQ(s.ring.entries, 0);
    uint32_t missing = 0, both = 0;
    for (uint32_t x = 1; x < next; x++) {
        missing += !s.received[x];
        both += s.received[x] && s.lost_flag[x];
    }
    CHECK_EQ(missing, s.lost);
    CHECK_EQ(both, 0);
    CHECK(s.lost <= s.ring.dropped);
    CHECK_EQ(s.st.unnumbered, 0);
    if (expect_no_loss) {
        CHECK_EQ(s.ring.dropped, 0);
        CHECK_EQ(s.lost, 0);
    }
    printf("  %-34s cap %7zu: %u records, %d reconnects, %u evicted, %u lost\n", "acked delivery sim", cap,
           (unsigned)(next - 1), reconnects, (unsigned)s.ring.dropped, (unsigned)s.lost);
    free(s.mem);
}

void test_sim(void)
{
    s_rng = 2024;
    run(3 * 1024, 60000, false);          // overflows all the time
    run(24 * 1024, 60000, false);         // the internal RAM fallback ring
    run(1024 * 1024, 60000, true);        // the smallest PSRAM ring: nothing lost to dropouts
    run(4 * 1024 * 1024, 20000, true);    // the full PSRAM ring
}
