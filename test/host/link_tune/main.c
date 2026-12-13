// Host tests for link tuning: the record ring's PSRAM fallback ladder, the
// LL PDU alignment of Records frames, the transmit gate (link_tune.h) and the connection
// interval policy with its hysteresis, rate limit and refusal backoff
// (link_conn_policy.h).

#include <stdio.h>

#include "link_conn_policy.h"
#include "link_frame.h"
#include "link_tune.h"

static int s_failures;
static int s_checks;

#define CHECK(cond)                                                                  \
    do {                                                                             \
        s_checks++;                                                                  \
        if (!(cond)) {                                                               \
            s_failures++;                                                            \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                            \
    } while (0)

#define CHECK_EQ(a, b) CHECK((long long)(a) == (long long)(b))

#define KIB ((size_t)1024)
#define MIB ((size_t)1024 * 1024)

// ---------------------------------------------------------------------------
// Ring ladder

static void test_ladder(void)
{
    const size_t four[] = {4 * MIB, 3 * MIB, 2 * MIB, 1 * MIB, 512 * KIB, 256 * KIB, 128 * KIB, 0};
    for (int i = 0; i < 8; i++) {
        CHECK_EQ(link_ring_ladder(4 * MIB, i), four[i]);
    }
    const size_t odd[] = {3584 * KIB, 3 * MIB, 2 * MIB, 1 * MIB, 512 * KIB, 256 * KIB, 128 * KIB, 0};
    for (int i = 0; i < 8; i++) {
        CHECK_EQ(link_ring_ladder(3584 * KIB, i), odd[i]);
    }
    // A 1 MiB top continues by halving; a smaller top only below itself.
    const size_t one[] = {1 * MIB, 512 * KIB, 256 * KIB, 128 * KIB, 0};
    for (int i = 0; i < 5; i++) {
        CHECK_EQ(link_ring_ladder(1 * MIB, i), one[i]);
    }
    const size_t half[] = {512 * KIB, 256 * KIB, 128 * KIB, 0};
    for (int i = 0; i < 4; i++) {
        CHECK_EQ(link_ring_ladder(512 * KIB, i), half[i]);
    }
    CHECK_EQ(link_ring_ladder(384 * KIB, 1), 256 * KIB);
    CHECK_EQ(link_ring_ladder(128 * KIB, 1), 0);
    CHECK_EQ(link_ring_ladder(0, 0), 0);
    CHECK_EQ(link_ring_ladder(4 * MIB, -1), 0);
    // Every ladder strictly decreases and ends at the smallest PSRAM ring.
    for (size_t top = 1 * MIB; top <= 7 * MIB; top += 256 * KIB) {
        size_t prev = (size_t)-1;
        int n = 0;
        for (size_t s; (s = link_ring_ladder(top, n)) != 0; n++) {
            CHECK(s < prev);
            CHECK(s >= LINK_RING_MIN_PSRAM);
            prev = s;
        }
        CHECK_EQ(prev, LINK_RING_MIN_PSRAM);
        CHECK(n <= 11);
    }
}

static void test_fits(void)
{
    // One block holds it and the reserve stays free.
    CHECK(link_ring_fits(4 * MIB, 6 * MIB, 6 * MIB, 1 * MIB));
    CHECK(link_ring_fits(4 * MIB, 5 * MIB, 5 * MIB, 1 * MIB));      // exactly the reserve left
    CHECK(!link_ring_fits(4 * MIB, 5 * MIB - 1, 5 * MIB, 1 * MIB));  // one byte short
    CHECK(!link_ring_fits(4 * MIB, 7 * MIB, 4 * MIB - 1, 1 * MIB));  // fragmented
    CHECK(!link_ring_fits(4 * MIB, 3 * MIB, 3 * MIB, 0));            // more than is free
    CHECK(link_ring_fits(1 * MIB, 1 * MIB, 1 * MIB, 0));
    CHECK(!link_ring_fits(0, 1 * MIB, 1 * MIB, 0));
}

// The size alloc picks: the first ladder step that fits (link_alloc.c,
// assuming the malloc then succeeds).
static size_t pick(size_t top, size_t free_bytes, size_t largest, size_t reserve)
{
    for (int i = 0;; i++) {
        size_t s = link_ring_ladder(top, i);
        if (s == 0 || link_ring_fits(s, free_bytes, largest, reserve)) {
            return s;
        }
    }
}

static void test_pick(void)
{
    // T-Display estimate: about 6.6 MiB free at link_init.
    CHECK_EQ(pick(4 * MIB, 6758 * KIB, 6700 * KIB, 1 * MIB), 4 * MIB);
    // Less free: the ladder steps down instead of dropping to internal RAM.
    CHECK_EQ(pick(4 * MIB, 4608 * KIB, 4608 * KIB, 1 * MIB), 3 * MIB);
    CHECK_EQ(pick(4 * MIB, 6 * MIB, 2560 * KIB, 1 * MIB), 2 * MIB);  // fragmented
    CHECK_EQ(pick(4 * MIB, 2 * MIB, 2 * MIB, 1 * MIB), 1 * MIB);
    // Under 2 MiB free (a 2 MiB PSRAM part): half a MiB or less, not the
    // internal ring.
    CHECK_EQ(pick(4 * MIB, 1946 * KIB, 1900 * KIB, 1 * MIB), 512 * KIB);
    CHECK_EQ(pick(4 * MIB, 1536 * KIB, 1536 * KIB, 1 * MIB), 512 * KIB);
    CHECK_EQ(pick(4 * MIB, 1300 * KIB, 1300 * KIB, 1 * MIB), 256 * KIB);
    CHECK_EQ(pick(4 * MIB, 1100 * KIB, 1100 * KIB, 1 * MIB), 0);  // internal ring
    CHECK_EQ(pick(4 * MIB, 0, 0, 1 * MIB), 0);                    // no PSRAM
    CHECK_EQ(pick(7 * MIB, 8 * MIB, 8 * MIB, 1 * MIB), 7 * MIB);
}

// ---------------------------------------------------------------------------
// LL PDU alignment

static void test_align_cases(void)
{
    // MTU 517 with DLE: 514 + 3 ATT + 4 L2CAP = 521 needs 251 + 251 + 19;
    // 495 + 7 = 502 is exactly two PDUs.
    CHECK_EQ(link_frame_align_ll(514, 251, 182), 495);
    // MTU 293 (an iPhone that connected while another link was up): 290 + 7
    // = 297 is 251 + 46; 244 + 7 fills one PDU.
    CHECK_EQ(link_frame_align_ll(290, 251, 182), 244);
    // Protocol minimum MTU 185: under one full PDU, unchanged.
    CHECK_EQ(link_frame_align_ll(182, 251, 182), 182);
    CHECK_EQ(link_frame_align_ll(200, 251, 182), 200);
    // No DLE: 27-octet PDUs, 19 of them for 506 + 7.
    CHECK_EQ(link_frame_align_ll(514, 27, 182), 506);
    CHECK_EQ(link_frame_align_ll(182, 27, 182), 182);  // 189 = 7 x 27
    // Unknown data length, or a floor above the aligned size: unchanged.
    CHECK_EQ(link_frame_align_ll(514, 0, 182), 514);
    CHECK_EQ(link_frame_align_ll(514, 251, 500), 514);
}

static void test_align_sweep(void)
{
    const uint16_t lls[] = {27, 64, 123, 200, 251};
    for (unsigned k = 0; k < sizeof(lls) / sizeof(lls[0]); k++) {
        uint16_t ll = lls[k];
        for (uint16_t mtu = 185; mtu <= 527; mtu++) {
            size_t payload = link_frame_payload(mtu);
            size_t r = link_frame_align_ll(payload, ll, 182);
            CHECK(r <= payload);
            CHECK(r >= 182);
            CHECK(r <= LINK_FRAME_MAX);
            if (r != payload) {
                CHECK_EQ((r + LINK_ATT_HEADER + LINK_L2CAP_HEADER) % ll, 0);
                CHECK(r + ll > payload);  // the most whole PDUs that fit
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Transmit gate

static void test_tx_reserve(void)
{
    CHECK_EQ(link_tx_reserve(0), 0);
    CHECK_EQ(link_tx_reserve(-3), 0);
    CHECK_EQ(link_tx_reserve(1), 0);
    CHECK_EQ(link_tx_reserve(8), 4);    // at most half: the gate can open
    CHECK_EQ(link_tx_reserve(20), 10);
    CHECK_EQ(link_tx_reserve(40), 10);  // the minimum
    CHECK_EQ(link_tx_reserve(64), 16);  // the T-Display's msys totals: unchanged
    CHECK_EQ(link_tx_reserve(200), 50);
    for (int total = 1; total <= 400; total++) {
        int r = link_tx_reserve(total);
        CHECK(r <= total / 2);
        CHECK(r >= 0);
        int64_t since = -1;
        CHECK(link_tx_gate_step(&since, total, r, 0) == LINK_TX_OPEN);  // a full pool always opens it
    }
}

static void test_tx_gate(void)
{
    const int64_t M = LINK_TX_GATE_MAX_MS;
    int64_t since = -1;
    CHECK(link_tx_gate_step(&since, 16, 16, 0) == LINK_TX_OPEN);
    CHECK_EQ(since, -1);
    CHECK(link_tx_gate_step(&since, 0, 0, 5) == LINK_TX_OPEN);  // no reserve
    // First refusal starts the timer; no probe before a full period.
    CHECK(link_tx_gate_step(&since, 15, 16, 100) == LINK_TX_CLOSED);
    CHECK_EQ(since, 100);
    CHECK(link_tx_gate_step(&since, 15, 16, 100 + M - 1) == LINK_TX_CLOSED);
    CHECK(link_tx_gate_step(&since, 15, 16, 100 + M) == LINK_TX_PROBE);
    // A probe restarts the timer: the very next frame waits a period again.
    CHECK_EQ(since, 100 + M);
    CHECK(link_tx_gate_step(&since, 15, 16, 100 + M) == LINK_TX_CLOSED);
    CHECK(link_tx_gate_step(&since, 0, 16, 100 + 2 * M - 1) == LINK_TX_CLOSED);
    CHECK(link_tx_gate_step(&since, 0, 16, 100 + 2 * M) == LINK_TX_PROBE);
    // Recovery opens it and clears the timer; a new refusal starts over.
    CHECK(link_tx_gate_step(&since, 16, 16, 100 + 2 * M + 1) == LINK_TX_OPEN);
    CHECK_EQ(since, -1);
    CHECK(link_tx_gate_step(&since, 3, 16, 100 + 2 * M + 2) == LINK_TX_CLOSED);
    CHECK(link_tx_gate_step(&since, 3, 16, 100 + 2 * M + 3) == LINK_TX_CLOSED);

    // Sustained saturation over a minute, one decision per millisecond: at
    // most one probe per period, and never none for longer than a period
    // plus one decision (Records never stall).
    since = -1;
    int probes = 0;
    int64_t last = 0;
    int64_t worst_gap = 0;
    for (int64_t t = 0; t <= 60000; t++) {
        if (link_tx_gate_step(&since, 1, 16, t) == LINK_TX_PROBE) {
            if (probes > 0 && t - last < M) {
                CHECK(false);
            }
            if (t - last > worst_gap) {
                worst_gap = t - last;
            }
            last = t;
            probes++;
        }
    }
    CHECK_EQ(probes, 60);
    CHECK(worst_gap <= M);
}

// ---------------------------------------------------------------------------
// Connection interval policy

typedef struct {
    lcp_config_t cfg;
    lcp_state_t s;
    int64_t now;
    int requests;
    lcp_request_t last;
} sim_t;

static void sim_init(sim_t *m, size_t ring_cap)
{
    lcp_config_default(&m->cfg, ring_cap);
    m->now = 1000;
    m->requests = 0;
    lcp_init(&m->s, m->now, &m->cfg);
}

// Runs the 20 ms link task loop for ms. Returns the requests made.
static int run(sim_t *m, int64_t ms, size_t backlog, bool raw, uint16_t itvl)
{
    int n = 0;
    for (int64_t end = m->now + ms; m->now < end; m->now += 20) {
        lcp_request_t req;
        if (lcp_step(&m->s, &m->cfg, m->now, backlog, raw, itvl, &req)) {
            m->last = req;
            m->requests++;
            n++;
        }
    }
    return n;
}

// Apple's accessory rules for connection parameter requests.
static bool apple_ok(const lcp_request_t *r)
{
    unsigned min_x4 = r->itvl_min * 5u;  // 1.25 ms units to 0.25 ms
    unsigned max_x4 = r->itvl_max * 5u;
    bool min_ok = min_x4 >= 60 && min_x4 % 60 == 0;
    bool max_ok = max_x4 >= min_x4 + 60 || (min_x4 == 60 && max_x4 == 60);
    unsigned max_ms_x4 = max_x4 * (r->latency + 1u);
    bool lat_ok = r->latency <= 30 && max_ms_x4 <= 2000 * 4;
    unsigned timeout_ms = r->timeout * 10u;
    // 2 to 6 s in older guideline releases, 6 to 18 s in later ones.
    bool timeout_ok = timeout_ms == 6000 && max_ms_x4 * 3 < timeout_ms * 4;
    return r->itvl_min <= r->itvl_max && min_ok && max_ok && lat_ok && timeout_ok;
}

static void test_config(void)
{
    lcp_config_t c;
    lcp_config_default(&c, 4 * MIB);
    CHECK_EQ(c.enter_bytes, 16 * KIB);
    CHECK_EQ(c.leave_bytes, 2 * KIB);
    lcp_config_default(&c, 24 * KIB);  // internal ring
    CHECK_EQ(c.enter_bytes, 6 * KIB);
    CHECK_EQ(c.leave_bytes, 1536);
    CHECK(lcp_satisfied(LCP_FAST, 12) && lcp_satisfied(LCP_FAST, 6) && !lcp_satisfied(LCP_FAST, 13));
    CHECK(lcp_satisfied(LCP_LIVE, 24) && lcp_satisfied(LCP_LIVE, 80) && !lcp_satisfied(LCP_LIVE, 23));
}

static void test_live_satisfied(void)
{
    sim_t m;
    sim_init(&m, 4 * MIB);
    // iOS default 30 ms, no backlog: nothing to ask, ever.
    CHECK_EQ(run(&m, 60000, 0, false, 24), 0);
    // A slow link (100 ms) is left alone while it keeps up.
    CHECK_EQ(run(&m, 60000, 4 * KIB, false, 80), 0);
}

static void test_live_request(void)
{
    sim_t m;
    sim_init(&m, 4 * MIB);
    // Android high priority (11.25 ms) and no backlog: a live request, but
    // only after the start delay.
    CHECK_EQ(run(&m, 4900, 0, false, 9), 0);
    CHECK_EQ(run(&m, 200, 0, false, 9), 1);
    CHECK_EQ(m.last.mode, LCP_LIVE);
    CHECK_EQ(m.last.itvl_min, 24);
    CHECK_EQ(m.last.itvl_max, 36);
    CHECK(apple_ok(&m.last));
    // While pending, nothing more.
    CHECK_EQ(run(&m, 20000, 0, false, 9), 0);
    // Granted at 30 ms: quiet from then on.
    lcp_on_update(&m.s, &m.cfg, m.now, 0, 24);
    CHECK_EQ(run(&m, 60000, 0, false, 24), 0);
}

static void test_fast_and_hysteresis(void)
{
    sim_t m;
    sim_init(&m, 4 * MIB);
    m.now += 5000;
    CHECK_EQ(run(&m, 100, 16 * KIB, false, 24), 1);
    CHECK_EQ(m.last.mode, LCP_FAST);
    CHECK_EQ(m.last.itvl_min, 12);
    CHECK_EQ(m.last.itvl_max, 12);
    CHECK_EQ(m.last.latency, 0);
    CHECK_EQ(m.last.timeout, 600);
    CHECK(apple_ok(&m.last));
    lcp_on_update(&m.s, &m.cfg, m.now, 0, 12);
    // Backlog between the thresholds, or below for under 10 s: stays fast.
    CHECK_EQ(run(&m, 30000, 8 * KIB, false, 12), 0);
    CHECK_EQ(m.s.mode, LCP_FAST);
    CHECK_EQ(run(&m, 9000, 1 * KIB, false, 12), 0);
    CHECK_EQ(m.s.mode, LCP_FAST);
    // A burst above leave_bytes restarts the 10 s.
    CHECK_EQ(run(&m, 20, 3 * KIB, false, 12), 0);
    CHECK_EQ(run(&m, 9000, 1 * KIB, false, 12), 0);
    CHECK_EQ(m.s.mode, LCP_FAST);
    // 10 s at or below 2 KiB: live, and one request for it.
    CHECK_EQ(run(&m, 2000, 2 * KIB, false, 12), 1);
    CHECK_EQ(m.s.mode, LCP_LIVE);
    CHECK_EQ(m.last.mode, LCP_LIVE);
    CHECK(apple_ok(&m.last));
}

static void test_no_flapping(void)
{
    sim_t m;
    sim_init(&m, 4 * MIB);
    m.now += 5000;
    // The backlog swings across the enter threshold every 100 ms for a
    // minute, and the phone grants each request at once.
    int requests = 0;
    for (int i = 0; i < 600; i++) {
        size_t backlog = (i & 1) ? 17 * KIB : 15 * KIB;
        uint16_t itvl = m.s.mode == LCP_FAST && m.s.granted ? 12 : 24;
        for (int t = 0; t < 5; t++) {
            lcp_request_t req;
            if (lcp_step(&m.s, &m.cfg, m.now, backlog, false, itvl, &req)) {
                requests++;
                lcp_on_update(&m.s, &m.cfg, m.now, 0, req.itvl_min);
            }
            m.now += 20;
        }
    }
    CHECK_EQ(requests, 1);  // fast once, and it stays fast
    CHECK_EQ(m.s.mode, LCP_FAST);
}

static void test_raw_forces_fast(void)
{
    sim_t m;
    sim_init(&m, 4 * MIB);
    m.now += 5000;
    CHECK_EQ(run(&m, 100, 0, true, 24), 1);
    CHECK_EQ(m.last.mode, LCP_FAST);
}

static void test_refusals_back_off_and_stop(void)
{
    sim_t m;
    sim_init(&m, 4 * MIB);
    m.now += 5000;
    int64_t times[8];
    int n = 0;
    // The phone refuses every fast request. Requests come at most 3 times,
    // spaced by the doubling backoff, then never again on this connection.
    for (int64_t end = m.now + 600000; m.now < end; m.now += 20) {
        lcp_request_t req;
        if (lcp_step(&m.s, &m.cfg, m.now, 64 * KIB, false, 24, &req)) {
            if (n < 8) {
                times[n] = m.now;
            }
            n++;
            lcp_on_update(&m.s, &m.cfg, m.now + 100, 0x23b, 24);  // HCI 0x3B, unacceptable parameters
        }
    }
    CHECK_EQ(n, 3);
    CHECK(times[1] - times[0] >= 10000);
    CHECK(times[2] - times[1] >= 20000);
    // Mode changes do not reset the count: back to live and fast again.
    CHECK_EQ(run(&m, 20000, 0, false, 24), 0);
    CHECK_EQ(run(&m, 60000, 64 * KIB, false, 24), 0);
}

static void test_granted_elsewhere_counts_as_refused(void)
{
    sim_t m;
    sim_init(&m, 4 * MIB);
    m.now += 5000;
    CHECK_EQ(run(&m, 100, 64 * KIB, false, 24), 1);
    // iOS accepted but chose 30 ms: not what was asked.
    lcp_on_update(&m.s, &m.cfg, m.now, 0, 24);
    CHECK_EQ(m.s.refusals[LCP_FAST], 1);
    CHECK(!m.s.granted);
    CHECK_EQ(run(&m, 9900, 64 * KIB, false, 24), 0);  // backoff 10 s
    CHECK_EQ(run(&m, 200, 64 * KIB, false, 24), 1);
}

static void test_no_answer_times_out(void)
{
    sim_t m;
    sim_init(&m, 4 * MIB);
    m.now += 5000;
    CHECK_EQ(run(&m, 100, 64 * KIB, false, 24), 1);
    CHECK_EQ(run(&m, 44000, 64 * KIB, false, 24), 0);
    CHECK(m.s.pending);
    // Past 45 s: refused, then retried after the 10 s backoff.
    CHECK_EQ(run(&m, 1000, 64 * KIB, false, 24), 0);
    CHECK(!m.s.pending);
    CHECK_EQ(m.s.refusals[LCP_FAST], 1);
    CHECK_EQ(run(&m, 10000, 64 * KIB, false, 24), 1);
}

static void test_phone_override(void)
{
    sim_t m;
    sim_init(&m, 4 * MIB);
    m.now += 5000;
    CHECK_EQ(run(&m, 100, 0, false, 9), 1);
    lcp_on_update(&m.s, &m.cfg, m.now, 0, 24);
    CHECK(m.s.granted);
    // The phone moves back to 11.25 ms on its own: counted, and the board
    // asks again only after the backoff.
    lcp_on_update(&m.s, &m.cfg, m.now, 0, 9);
    CHECK_EQ(m.s.refusals[LCP_LIVE], 1);
    CHECK_EQ(run(&m, 9900, 0, false, 9), 0);
    CHECK_EQ(run(&m, 200, 0, false, 9), 1);
    // The phone's own changes that keep the interval acceptable are fine.
    lcp_on_update(&m.s, &m.cfg, m.now, 0, 24);
    lcp_on_update(&m.s, &m.cfg, m.now, 0, 36);
    CHECK_EQ(m.s.refusals[LCP_LIVE], 1);
}

static void test_rate_limit_and_settle(void)
{
    sim_t m;
    sim_init(&m, 4 * MIB);
    m.now += 5000;
    CHECK_EQ(run(&m, 100, 64 * KIB, false, 24), 1);
    lcp_on_update(&m.s, &m.cfg, m.now, 0, 12);
    // The backlog drains and the mode goes live after 10 s; the live request
    // follows at once, since 5 s have passed since the last one.
    CHECK_EQ(run(&m, 10100, 0, false, 12), 1);
    int64_t live_at = m.now;
    lcp_on_update(&m.s, &m.cfg, m.now, 0, 24);
    // A backlog right after: no fast request for 5 s (the gap), and none
    // within 2 s of any update.
    CHECK_EQ(run(&m, 4800, 64 * KIB, false, 24), 0);
    CHECK_EQ(run(&m, 400, 64 * KIB, false, 24), 1);
    CHECK(m.now - live_at >= 5000);
    // An update from the phone (here a PHY-driven interval change) delays the
    // next request by the settle time.
    lcp_on_update(&m.s, &m.cfg, m.now, 0, 24);  // answer: refused (30 ms)
    lcp_on_update(&m.s, &m.cfg, m.now, 0, 24);
    CHECK_EQ(m.s.quiet_until_ms, m.now + 2000);
}

static void test_unknown_interval(void)
{
    sim_t m;
    sim_init(&m, 4 * MIB);
    CHECK_EQ(run(&m, 60000, 64 * KIB, false, 0), 0);
}

int main(void)
{
    test_ladder();
    test_fits();
    test_pick();
    test_align_cases();
    test_align_sweep();
    test_tx_reserve();
    test_tx_gate();
    test_config();
    test_live_satisfied();
    test_live_request();
    test_fast_and_hysteresis();
    test_no_flapping();
    test_raw_forces_fast();
    test_refusals_back_off_and_stop();
    test_granted_elsewhere_counts_as_refused();
    test_no_answer_times_out();
    test_phone_override();
    test_rate_limit_and_settle();
    test_unknown_interval();
    if (s_failures != 0) {
        fprintf(stderr, "link_tune: %d of %d checks failed\n", s_failures, s_checks);
        return 1;
    }
    printf("link_tune: %d checks passed\n", s_checks);
    return 0;
}
