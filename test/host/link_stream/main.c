// Host tests for acked, resumable Records (docs/protocol.md section 8) and
// the orphan policy (section 5): the numbered ring with cursors
// (link_ring.c), the record stream (link_stream.c: rseq, resume, acks, live
// first, protocol 1.0 behavior, the current survey's records), link_orphan.c
// and the clock source rules (link_time.c).
//
// Usage: link_stream_test <fixtures-root>   (test/fixtures)

#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "ns_board.pb.h"
#include "ns_proto_fit.h"
#include "pb_decode.h"
#include "pb_encode.h"

int g_failures;
int g_checks;
const char *g_fixtures;

static uint32_t s_next_random;

void test_random_reset(uint32_t first)
{
    s_next_random = first;
}

uint32_t test_random(void)
{
    // A zero first, so the stream must skip it.
    uint32_t v = s_next_random;
    s_next_random = s_next_random == 0 ? 0x5EED1234 : s_next_random * 2654435761u + 1;
    return v;
}

size_t test_refit(const uint8_t *rec, size_t len, size_t max, uint8_t *out)
{
    static ns_board_v1_Record r;
    pb_istream_t is = pb_istream_from_buffer(rec, len);
    if (!pb_decode(&is, ns_board_v1_Record_fields, &r) || !ns_proto_fit_record(&r, max)) {
        return 0;
    }
    pb_ostream_t os = pb_ostream_from_buffer(out, LINK_FRAME_MAX);
    return pb_encode(&os, ns_board_v1_Record_fields, &r) ? os.bytes_written : 0;
}

static bool read_varint(const uint8_t *p, size_t n, size_t *off, uint32_t *v)
{
    *v = 0;
    for (unsigned shift = 0; shift < 35; shift += 7) {
        if (*off >= n) {
            return false;
        }
        uint8_t b = p[(*off)++];
        *v |= (uint32_t)(b & 0x7F) << shift;
        if ((b & 0x80) == 0) {
            return true;
        }
    }
    return false;
}

bool test_decode_batch(const uint8_t *frame, size_t len, test_batch_t *out)
{
    memset(out, 0, sizeof(*out));
    if (len < 3) {
        return false;
    }
    out->seq = (uint16_t)(frame[0] | (frame[1] << 8));
    size_t off = 2;
    uint32_t blen;
    if (!read_varint(frame, len, &off, &blen) || off + blen != len) {
        return false;  // exactly one RecordBatch per Records frame
    }
    out->batch = frame + off;
    out->batch_len = blen;
    static ns_board_v1_RecordBatch b;
    pb_istream_t is = pb_istream_from_buffer(out->batch, blen);
    if (!pb_decode(&is, ns_board_v1_RecordBatch_fields, &b)) {
        return false;
    }
    out->time_synced = b.time_synced;
    out->first_rseq = b.first_rseq;
    out->backlog = b.backlog;
    out->count = b.records_count;
    return true;
}

size_t test_record(uint32_t id, size_t ssid_len, uint8_t *out)
{
    ns_board_v1_Record r = ns_board_v1_Record_init_zero;
    r.which_kind = ns_board_v1_Record_ap_tag;
    r.kind.ap.board_time_ms = id;
    r.kind.ap.channel = 6;
    r.kind.ap.bssid[5] = (uint8_t)id;
    r.kind.ap.ssid.size = (pb_size_t)(ssid_len > 32 ? 32 : ssid_len);
    memset(r.kind.ap.ssid.bytes, 'a' + (int)(id % 26), r.kind.ap.ssid.size);
    pb_ostream_t os = pb_ostream_from_buffer(out, LINK_FRAME_MAX);
    return pb_encode(&os, ns_board_v1_Record_fields, &r) ? os.bytes_written : 0;
}

uint64_t test_record_id(const uint8_t *rec, size_t len)
{
    static ns_board_v1_Record r;
    pb_istream_t is = pb_istream_from_buffer(rec, len);
    if (!pb_decode(&is, ns_board_v1_Record_fields, &r) || r.which_kind != ns_board_v1_Record_ap_tag) {
        return 0;
    }
    return r.kind.ap.board_time_ms;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s <fixtures-root>\n", argv[0]);
        return 2;
    }
    g_fixtures = argv[1];
    printf("link_stream\n");
    test_ring();
    test_stream();
    test_sim();
    test_orphan();
    test_survey();
    if (g_failures) {
        printf("FAILED: %d of %d checks\n", g_failures, g_checks);
        return 1;
    }
    printf("link_stream: %d checks passed\n", g_checks);
    return 0;
}
