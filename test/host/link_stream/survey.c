// The current survey's records (link_stream_survey_started, the location
// window's measure).

#include <stdlib.h>
#include <string.h>

#include "check.h"

#define CONN 7

static link_ring_t s_ring;
static link_stream_t s_st;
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

static void store(uint32_t id)
{
    size_t n = test_record(id, 10, s_rec);
    CHECK_EQ(link_stream_store(&s_st, LINK_TAG_SYNCED, s_rec, n, false, 0), LINK_STORE_OK);
}

// The board_time_ms (test id) of the oldest record of the survey, 0 if none.
static uint64_t survey_oldest_id(void)
{
    link_ring_cursor_t c;
    if (!link_stream_survey_oldest(&s_st, &c)) {
        return 0;
    }
    size_t n = link_ring_cursor_read(&s_ring, &c, s_rec, sizeof(s_rec), NULL);
    return test_record_id(s_rec, n);
}

// Records held from an earlier survey (stopped with records unacked) do not
// count for the new survey's location window, and stay stored.
static void test_survey_mark(void)
{
    setup(64 * 1024);
    // Before any Start (an autostarted survey): every stored record counts.
    CHECK_EQ(survey_oldest_id(), 0);
    for (uint32_t i = 1; i <= 20; i++) {
        store(i);
    }
    CHECK_EQ(survey_oldest_id(), 1);

    // A new survey with 20 held records: none of them is its record yet.
    link_stream_survey_started(&s_st);
    CHECK_EQ(survey_oldest_id(), 0);
    CHECK_EQ(s_ring.entries, 20);
    for (uint32_t i = 101; i <= 110; i++) {
        store(i);
    }
    CHECK_EQ(survey_oldest_id(), 101);
    CHECK_EQ(s_ring.entries, 30);

    // The held records still go out to an acked phone (as backlog) and are
    // acknowledged as usual.
    link_resume_t res;
    link_stream_begin(&s_st, CONN, true, 0, 0, 0, &res);
    CHECK_EQ(res.first_available_rseq, 1);
    link_stream_ack(&s_st, CONN, link_stream_id(&s_st), 15, UINT32_MAX);
    CHECK_EQ(survey_oldest_id(), 101);  // acks below the mark change nothing
    // Acks past the mark: the survey's oldest unacked record follows.
    link_stream_ack(&s_st, CONN, link_stream_id(&s_st), 23, UINT32_MAX);
    CHECK_EQ(s_ring.tail_rseq, 24);
    CHECK_EQ(survey_oldest_id(), 104);
    link_stream_ack(&s_st, CONN, link_stream_id(&s_st), 30, UINT32_MAX);
    CHECK_EQ(survey_oldest_id(), 0);
    store(111);
    CHECK_EQ(survey_oldest_id(), 111);

    // A second Start while surveying is not passed on (link_control.c), but
    // a later survey moves the mark again.
    link_stream_survey_started(&s_st);
    CHECK_EQ(survey_oldest_id(), 0);
    store(201);
    CHECK_EQ(survey_oldest_id(), 201);
}

// Eviction past the mark (a full ring with a phone) moves it up too.
static void test_survey_evicted(void)
{
    setup(2048);
    for (uint32_t i = 1; i <= 10; i++) {
        store(i);
    }
    link_stream_survey_started(&s_st);
    store(1001);
    CHECK_EQ(survey_oldest_id(), 1001);
    for (uint32_t i = 1002; i <= 1400; i++) {
        store(i);
    }
    CHECK(s_ring.dropped > 10);
    uint64_t want = 0;
    link_ring_cursor_t t;
    link_ring_cursor_tail(&s_ring, &t);
    size_t n = link_ring_cursor_read(&s_ring, &t, s_rec, sizeof(s_rec), NULL);
    want = test_record_id(s_rec, n);
    CHECK(want > 1001);
    CHECK_EQ(survey_oldest_id(), want);
}

// The rseq restart drops every stored record: all later ones are the
// survey's.
static void test_survey_restart(void)
{
    setup(64 * 1024);
    link_ring_restart(&s_ring, UINT32_MAX - 3);
    store(1);
    store(2);
    link_stream_survey_started(&s_st);
    store(3);
    CHECK_EQ(survey_oldest_id(), 3);
    store(4);  // the restart: 1 to 3 dropped, 4 numbered 1
    CHECK_EQ(s_ring.tail_rseq, 1);
    CHECK_EQ(survey_oldest_id(), 4);
    store(5);
    CHECK_EQ(survey_oldest_id(), 4);
}

void test_survey(void)
{
    test_survey_mark();
    test_survey_evicted();
    test_survey_restart();
}
