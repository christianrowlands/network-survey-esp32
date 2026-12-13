// Checks shared by the link_stream host test files.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "link_stream.h"

extern int g_failures;
extern int g_checks;

#define CHECK(cond)                                                                  \
    do {                                                                             \
        g_checks++;                                                                  \
        if (!(cond)) {                                                               \
            g_failures++;                                                            \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                            \
    } while (0)

#define CHECK_EQ(a, b)                                                                                         \
    do {                                                                                                       \
        long long a_ = (long long)(a), b_ = (long long)(b);                                                    \
        g_checks++;                                                                                            \
        if (a_ != b_) {                                                                                        \
            g_failures++;                                                                                      \
            fprintf(stderr, "%s:%d: CHECK_EQ failed: %s == %s (%lld != %lld)\n", __FILE__, __LINE__, #a, #b, \
                    a_, b_);                                                                                   \
        }                                                                                                      \
    } while (0)

// The stream ids the tests' random function hands out, in order.
void test_random_reset(uint32_t first);
uint32_t test_random(void);

// The firmware's re-trim (link_sink.c refit): decode, ns_proto_fit_record,
// encode.
size_t test_refit(const uint8_t *rec, size_t len, size_t max, uint8_t *out);

// A decoded Records frame: its RecordBatch fields. False if it does not
// decode as one frame holding one RecordBatch.
typedef struct {
    uint16_t seq;
    bool time_synced;
    uint32_t first_rseq;
    bool backlog;
    int count;
    const uint8_t *batch;  // the RecordBatch bytes inside the frame
    size_t batch_len;
} test_batch_t;

bool test_decode_batch(const uint8_t *frame, size_t len, test_batch_t *out);

// One test record of len bytes (an AP with an SSID filler) whose
// board_time_ms is id, encoded into out. Returns its length.
size_t test_record(uint32_t id, size_t len, uint8_t *out);

// board_time_ms of an encoded test record, 0 if it does not decode.
uint64_t test_record_id(const uint8_t *rec, size_t len);

void test_ring(void);
void test_stream(void);
void test_sim(void);
void test_orphan(void);
void test_survey(void);
