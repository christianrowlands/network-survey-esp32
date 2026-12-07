// Host tests for the link task's soft-off steps (link_shut.h): the survey
// stops first, records drain only while a phone takes them and only until
// the deadline, and the turn-off is done once the OFF Status has gone out.

#include <stdio.h>

#include "link_shut.h"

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

// Shorthand: one link task tick.
static link_shut_act_t step(link_shut_t *s, int64_t now, bool empty, bool phone, bool status_due)
{
    return link_shut_step(s, now, empty, phone, status_due);
}

static void test_idle(void)
{
    link_shut_t s;
    link_shut_init(&s);
    // Nothing requested: nothing happens, whatever the link looks like.
    for (int i = 0; i < 5; i++) {
        CHECK_EQ(step(&s, i * 20, i & 1, i & 2, i & 4), LINK_SHUT_ACT_NONE);
    }
    CHECK(!link_shut_done(&s));
    CHECK_EQ(s.state, LINK_SHUT_NONE);
}

// Records drain to a connected phone, then OFF, then its Status.
static void test_flush_then_off(void)
{
    link_shut_t s;
    link_shut_init(&s);
    link_shut_request(&s, 3000);
    CHECK_EQ(s.state, LINK_SHUT_REQUESTED);
    CHECK_EQ(step(&s, 1000, false, true, false), LINK_SHUT_ACT_BEGIN);
    CHECK_EQ(s.state, LINK_SHUT_FLUSHING);
    // Still records, phone taking them, before the deadline: keep going.
    CHECK_EQ(step(&s, 1020, false, true, false), LINK_SHUT_ACT_NONE);
    CHECK_EQ(step(&s, 3999, false, true, false), LINK_SHUT_ACT_NONE);
    // All sent.
    CHECK_EQ(step(&s, 2500 + 1000, true, true, false), LINK_SHUT_ACT_SET_OFF);
    CHECK(s.flushed);
    CHECK_EQ(s.state, LINK_SHUT_OFF);
    // The Status met a full stack: still due, so not done.
    CHECK_EQ(step(&s, 3520, true, true, true), LINK_SHUT_ACT_NONE);
    CHECK(!link_shut_done(&s));
    CHECK_EQ(step(&s, 3540, true, true, false), LINK_SHUT_ACT_NONE);
    CHECK(link_shut_done(&s));
    // Done stays done.
    CHECK_EQ(step(&s, 3560, false, false, true), LINK_SHUT_ACT_NONE);
    CHECK(link_shut_done(&s));
}

// The deadline ends the flush with records left.
static void test_deadline(void)
{
    link_shut_t s;
    link_shut_init(&s);
    link_shut_request(&s, 3000);
    CHECK_EQ(step(&s, 10000, false, true, false), LINK_SHUT_ACT_BEGIN);
    CHECK_EQ(step(&s, 12999, false, true, false), LINK_SHUT_ACT_NONE);
    CHECK_EQ(step(&s, 13000, false, true, false), LINK_SHUT_ACT_SET_OFF);
    CHECK(!s.flushed);
    CHECK_EQ(step(&s, 13020, false, true, false), LINK_SHUT_ACT_NONE);
    CHECK(link_shut_done(&s));
}

// With no phone taking records there is nothing to wait for.
static void test_no_phone(void)
{
    link_shut_t s;
    link_shut_init(&s);
    link_shut_request(&s, 3000);
    CHECK_EQ(step(&s, 0, false, false, false), LINK_SHUT_ACT_BEGIN);
    CHECK_EQ(step(&s, 20, false, false, false), LINK_SHUT_ACT_SET_OFF);
    CHECK(!s.flushed);
    // Nothing buffered and no phone: flushed.
    link_shut_init(&s);
    link_shut_request(&s, 3000);
    CHECK_EQ(step(&s, 0, true, false, false), LINK_SHUT_ACT_BEGIN);
    CHECK_EQ(step(&s, 20, true, false, false), LINK_SHUT_ACT_SET_OFF);
    CHECK(s.flushed);
    // The phone leaves mid-flush.
    link_shut_init(&s);
    link_shut_request(&s, 3000);
    CHECK_EQ(step(&s, 0, false, true, false), LINK_SHUT_ACT_BEGIN);
    CHECK_EQ(step(&s, 20, false, true, false), LINK_SHUT_ACT_NONE);
    CHECK_EQ(step(&s, 40, false, false, false), LINK_SHUT_ACT_SET_OFF);
    CHECK(!s.flushed);
}

// A second request neither restarts nor stretches the flush.
static void test_second_request(void)
{
    link_shut_t s;
    link_shut_init(&s);
    link_shut_request(&s, 3000);
    CHECK_EQ(step(&s, 0, false, true, false), LINK_SHUT_ACT_BEGIN);
    link_shut_request(&s, 60000);
    CHECK_EQ(s.state, LINK_SHUT_FLUSHING);
    CHECK_EQ(s.flush_ms, 3000);
    CHECK_EQ(step(&s, 3000, false, true, false), LINK_SHUT_ACT_SET_OFF);
    link_shut_request(&s, 3000);
    CHECK_EQ(s.state, LINK_SHUT_OFF);
    // A flush time of 0 goes straight to OFF on the next step.
    link_shut_init(&s);
    link_shut_request(&s, 0);
    CHECK_EQ(step(&s, 500, false, true, false), LINK_SHUT_ACT_BEGIN);
    CHECK_EQ(step(&s, 500, false, true, false), LINK_SHUT_ACT_SET_OFF);
}

int main(void)
{
    test_idle();
    test_flush_then_off();
    test_deadline();
    test_no_phone();
    test_second_request();
    if (s_failures) {
        fprintf(stderr, "link_shut: %d of %d checks failed\n", s_failures, s_checks);
        return 1;
    }
    printf("link_shut: OK (%d checks)\n", s_checks);
    return 0;
}
