// Host tests for link_ctl.c: which Control writes get no response
// (AckRecords, run even while a Control indication awaits confirmation) and
// which events may take the event queue's last places.

#include <stdio.h>
#include <string.h>

#include "link_ctl.h"
#include "ns_board.pb.h"
#include "pb_encode.h"

static int s_failures;

#define CHECK(cond)                                                                  \
    do {                                                                             \
        if (!(cond)) {                                                               \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            s_failures++;                                                            \
        }                                                                            \
    } while (0)

static size_t encode(const ns_board_v1_ControlRequest *req, uint8_t *out, size_t cap)
{
    pb_ostream_t os = pb_ostream_from_buffer(out, cap);
    CHECK(pb_encode(&os, ns_board_v1_ControlRequest_fields, req));
    return os.bytes_written;
}

static void test_no_response(void)
{
    uint8_t buf[ns_board_v1_ControlRequest_size];
    ns_board_v1_ControlRequest req = ns_board_v1_ControlRequest_init_zero;

    // AckRecords as the apps send it (request_id 0), and with a request_id.
    req.which_command = ns_board_v1_ControlRequest_ack_records_tag;
    req.command.ack_records.stream_id = 0x5EED1234;
    req.command.ack_records.through_rseq = 1399;
    size_t n = encode(&req, buf, sizeof(buf));
    CHECK(link_ctl_no_response(buf, n));
    req.request_id = 77;
    n = encode(&req, buf, sizeof(buf));
    CHECK(link_ctl_no_response(buf, n));
    // An empty AckRecords is still one (field present, length 0).
    req = (ns_board_v1_ControlRequest)ns_board_v1_ControlRequest_init_zero;
    req.which_command = ns_board_v1_ControlRequest_ack_records_tag;
    n = encode(&req, buf, sizeof(buf));
    CHECK(n == 2 && link_ctl_no_response(buf, n));

    // Fields in the other order: the command first, then request_id.
    const uint8_t swapped[] = {0x6A, 0x02, 0x10, 0x05, 0x08, 0x2A};  // ack_records{through 5}, request_id 42
    CHECK(link_ctl_no_response(swapped, sizeof(swapped)));

    // Commands that are answered.
    const pb_size_t answered[] = {
        ns_board_v1_ControlRequest_hello_tag, ns_board_v1_ControlRequest_set_time_tag,
        ns_board_v1_ControlRequest_start_tag, ns_board_v1_ControlRequest_stop_tag,
        ns_board_v1_ControlRequest_ping_tag,
    };
    for (size_t i = 0; i < sizeof(answered) / sizeof(answered[0]); i++) {
        req = (ns_board_v1_ControlRequest)ns_board_v1_ControlRequest_init_zero;
        req.request_id = 9;
        req.which_command = answered[i];
        if (answered[i] == ns_board_v1_ControlRequest_ping_tag) {
            req.command.ping.nonce = 0xACDC;
        }
        n = encode(&req, buf, sizeof(buf));
        CHECK(!link_ctl_no_response(buf, n));
    }

    // Two commands: the last one wins, as in the decode.
    const uint8_t ack_then_ping[] = {0x6A, 0x00, 0x62, 0x02, 0x08, 0x01};
    CHECK(!link_ctl_no_response(ack_then_ping, sizeof(ack_then_ping)));
    const uint8_t ping_then_ack[] = {0x62, 0x02, 0x08, 0x01, 0x6A, 0x00};
    CHECK(link_ctl_no_response(ping_then_ack, sizeof(ping_then_ack)));

    // Truncated or garbage writes get an error response, so they are not
    // response-less.
    req = (ns_board_v1_ControlRequest)ns_board_v1_ControlRequest_init_zero;
    req.which_command = ns_board_v1_ControlRequest_ack_records_tag;
    req.command.ack_records.stream_id = 1;
    req.command.ack_records.through_rseq = 100000;
    n = encode(&req, buf, sizeof(buf));
    for (size_t cut = 0; cut < n; cut++) {
        CHECK(!link_ctl_no_response(buf, cut));
    }
    const uint8_t garbage[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    CHECK(!link_ctl_no_response(garbage, sizeof(garbage)));
    const uint8_t wrong_wire[] = {0x68, 0x01};  // field 13 as a varint
    CHECK(!link_ctl_no_response(wrong_wire, sizeof(wrong_wire)));
    CHECK(!link_ctl_no_response(NULL, 0));
}

static void test_event_reserve(void)
{
    const link_event_type_t lifecycle[] = {LINK_EV_CONNECTED, LINK_EV_DISCONNECTED, LINK_EV_SUBSCRIBED,
                                           LINK_EV_INDICATE_DONE};
    const link_event_type_t other[] = {LINK_EV_OTA_ACK, LINK_EV_WAKE};
    for (size_t i = 0; i < sizeof(lifecycle) / sizeof(lifecycle[0]); i++) {
        CHECK(link_ev_lifecycle(lifecycle[i]));
        CHECK(link_ev_may_post(lifecycle[i], 1));
        CHECK(link_ev_may_post(lifecycle[i], LINK_EV_RESERVE));
        CHECK(!link_ev_may_post(lifecycle[i], 0));
    }
    for (size_t i = 0; i < sizeof(other) / sizeof(other[0]); i++) {
        CHECK(!link_ev_lifecycle(other[i]));
        CHECK(link_ev_may_post(other[i], LINK_EV_RESERVE + 1));
        CHECK(!link_ev_may_post(other[i], LINK_EV_RESERVE));
        CHECK(!link_ev_may_post(other[i], 1));
    }
}

int test_ctl(void)
{
    s_failures = 0;
    test_no_response();
    test_event_reserve();
    return s_failures;
}
