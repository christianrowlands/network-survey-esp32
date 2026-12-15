// Shared between the files of the link component. Not part of its API.
//   link.c          the link task (sending, per-connection state)
//   link_gatt.c     GATT callbacks, event queue, Control request slots
//   link_send.c     the Records and Raw send path (frames from the rings)
//   link_conn.c     the connection interval policy for the data connection
//   link_clock.c    the board clock
//   link_sink.c     the record ring and its stream, the record sink
//   link_sink_raw.c the raw ring and sink
//   link_stream.c   rseq, acked delivery, live first (pure, host tested)
//   link_orphan.c   the orphan policy (pure, host tested)
//   link_alloc.c    memory for the rings (PSRAM ladder)
//   link_control.c  Control commands and survey state
//   link_session.c  Hello, the orphan stop and the power-off hold
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "gatt_server.h"
#include "link.h"
#include "link_frame.h"
#include "ns_board.pb.h"

// --- link_control.c ---

void link_control_init(const link_survey_ops_t *ops, link_status_hook_t hook);

// Decodes and runs one ControlRequest written by conn. hello_ok is the
// connection's "compatible Hello answered" flag (read and updated). Returns
// false for a request that is never answered (AckRecords); otherwise fills
// resp, including the request_id. Runs in the link task.
bool link_control_handle(uint16_t conn, bool *hello_ok, const uint8_t *data, size_t len,
                         ns_board_v1_ControlResponse *resp);

// Fills time, state, role, uptime, heap, battery and bond fields, then the
// status hook's fields.
void link_control_fill_status(ns_board_v1_BoardStatus *status);

ns_board_v1_Role link_control_role(void);

// Stops a survey (nothing while not surveying) and records why, for
// BoardStatus.stop_reason. Link task or OTA.
void link_control_stop(ns_board_v1_StopReason reason);
ns_board_v1_StopReason link_control_stop_reason(void);

// --- link_session.c (link task) ---

// Answers Hello and starts the connection's Records session.
void link_session_hello(uint16_t conn, const ns_board_v1_Hello *hello, bool *hello_ok,
                        ns_board_v1_ControlResponse *resp);

// Called once a second: the orphan policy (protocol.md section 5).
void link_session_tick(bool bonded_phone_connected);

// Configure.raw_frames is on.
bool link_control_raw_enabled(void);

// Soft-off, link task: stops a survey and refuses Start, Configure and OTA
// from now on; then link_control_set_off enters BOARD_STATE_OFF.
void link_control_begin_shutdown(void);
void link_control_set_off(void);

// --- link_sink.c (record ring and stream) and link_sink_raw.c ---

esp_err_t link_sink_init(void);

// The lock that guards both rings and the stream.
void link_sink_lock(void);
void link_sink_unlock(void);

void link_clock_set_unix(uint64_t unix_ms);  // link_clock.c

// Sizes for what is queued from now on: records are trimmed to fit a Records
// frame of records_payload bytes, raw frames to the MTU (link_raw_snaplen).
void link_sink_set_fit(uint16_t mtu, size_t records_payload);

// A compatible Hello on conn starts its Records session (link_stream.h).
// With Hello.records_ack and the record ring in PSRAM, fills HelloResult
// fields 6 and 8 to 11; otherwise the connection works as in protocol 1.0.
void link_sink_session_begin(uint16_t conn, const ns_board_v1_Hello *hello, ns_board_v1_HelloResult *result);

// conn disconnected.
void link_sink_session_end(uint16_t conn);

// conn has acked delivery (it gets Records ahead of other connections).
bool link_sink_session_acked(uint16_t conn);

// AckRecords written by conn (ignored unless conn has acked delivery).
void link_sink_ack(uint16_t conn, const ns_board_v1_AckRecords *ack);

// Builds one Records frame for conn (a RecordBatch with one time base),
// sequence 0. Returns the frame length (0: nothing to send now, or a frame
// is already pending) and the record count.
size_t link_sink_build_records(uint16_t conn, uint8_t *buf, size_t payload, int *count);

// The frame link_send holds may still go to conn; false: forget it.
bool link_sink_records_pending_for(uint16_t conn);

// The pending Records frame went to the stack, or will not be sent (acked
// delivery sends its records again; otherwise they count as dropped).
void link_sink_records_sent(void);
void link_sink_records_give_up(void);

// Nothing stored waits to be sent on the session.
bool link_sink_records_all_sent(void);

// Encoded bytes of stored records not yet sent on the session, and the size
// of the record ring.
size_t link_sink_backlog_bytes(void);
size_t link_sink_ring_capacity(void);

// Records stored (sent or not, until freed).
uint32_t link_sink_stored_records(void);

// Orphan policy: drop new records rather than overwrite stored ones. The
// flag a drop sets is read and cleared by link_sink_take_storage_full.
void link_sink_set_no_evict(bool on);
bool link_sink_take_storage_full(void);

// A survey started (Start): the location window measures from here.
void link_sink_survey_started(void);

// Age of the oldest stored record of the current survey from its
// board_time_ms, -1 if none (records held from an earlier survey do not
// count: link_stream_survey_oldest).
int64_t link_sink_oldest_age_ms(void);

// Ring fill and drop counters, stream numbers and backlog for BoardStatus.
void link_sink_fill_status(ns_board_v1_BoardStatus *status);

// A Status with stream_id went to every phone that takes Status (0: none
// does). A stream restarted in the middle of a connection sends acked
// Records only after this (link_stream_announced).
void link_sink_stream_announced(uint32_t stream_id);

// Records submitted since the last call.
uint32_t link_sink_take_produced(void);

// n records went to the phone in one Records notification (link task).
void link_sink_count_sent(uint32_t n);

// A survey started: link_records_sent counts from 0 again.
void link_sink_reset_sent(void);

// link_sink_raw.c
void link_sink_raw_init(uint8_t *buf, size_t size);
void link_sink_raw_fit(uint16_t mtu);
// One Raw frame (RawFrame messages) from the raw ring into buf, sequence 0.
size_t link_sink_build_raw(uint8_t *buf, size_t payload, int *count);
void link_sink_clear_raw(void);
// Whether a connection past Hello is subscribed to Raw (link_raw_wanted).
void link_sink_set_raw_listener(bool listening);
// Raw frames lost after they left the ring.
void link_sink_raw_lost(uint32_t n);
// dropped_raw_frames; the caller holds the sink lock.
uint32_t link_sink_raw_dropped(void);

// --- link_alloc.c ---

// The record ring: the largest size of the PSRAM ladder that fits
// (CONFIG_NS_LINK_RING_PSRAM_KB down to 1 MiB, keeping
// CONFIG_NS_LINK_PSRAM_RESERVE_KB free), else 24 KiB of internal RAM. Logs
// free and largest PSRAM before and after. NULL if even that fails.
uint8_t *link_alloc_record_ring(size_t *size, bool *in_psram);

// The raw ring: 128 KiB of PSRAM, else 6 KiB of internal RAM.
uint8_t *link_alloc_raw_ring(size_t *size);

// --- link_send.c (link task) ---

typedef enum {
    LINK_DRAIN_EMPTY,      // nothing left to send, or the MTU is not known yet
    LINK_DRAIN_MORE,       // sent a full batch of frames; there may be more
    LINK_DRAIN_CONGESTED,  // stopped: transmit buffers below the reserve, or the stack refused
} link_drain_t;

// The stack could not take a notification now; the same frame can go later.
bool link_soft_error(int rc);

// Sends frames of chr (Records or Raw) to conn, numbered from seq.
link_drain_t link_send_drain(gatt_chr_t chr, uint16_t conn, link_seq_t *seq);

// A kept frame of conn gets a new number from the next subscription
// (chr GATT_CHR_COUNT: Records and Raw).
void link_send_unstamp(uint16_t conn, gatt_chr_t chr);

// No Records frame pending and every stored record sent (with acked
// delivery, records sent but not yet acknowledged count as sent).
bool link_send_records_idle(void);

// Raw is off: drops the raw ring and any pending Raw frame.
void link_send_drop_raw(void);

// Records frame payload for conn: the MTU's, cut to whole LL PDUs.
size_t link_records_payload(uint16_t conn, uint16_t mtu);

// --- link_conn.c (link task) ---

void link_conn_init(void);  // after link_sink_init

// Runs the interval policy for the data connection (have_peer false: none).
// Its state lasts while the connection does: a phone that unsubscribes and
// subscribes again keeps its refusal counts.
void link_conn_service(bool have_peer, uint16_t conn);

// A parameter update of conn finished (LINK_EV_CONN_UPDATE).
void link_conn_on_update(uint16_t conn, int status);

// conn went away (LINK_EV_DISCONNECTED): its policy state ends.
void link_conn_on_disconnect(uint16_t conn);

// Current connection interval of conn in microseconds, 0 if unknown.
uint32_t link_conn_interval_us(uint16_t conn);

// --- link_gatt.c ---

#define LINK_CTL_MAX 512  // largest ControlRequest write

typedef enum {
    LINK_EV_CONNECTED,
    LINK_EV_DISCONNECTED,
    LINK_EV_SUBSCRIBED,
    LINK_EV_INDICATE_DONE,
    LINK_EV_OTA_ACK,
    LINK_EV_WAKE,
    LINK_EV_CONN_UPDATE,  // status: 0 or the error of a refused request
} link_event_type_t;

typedef struct {
    uint8_t type;
    uint8_t chr;
    bool enabled;
    uint8_t len;
    uint16_t conn;
    int16_t status;
    uint8_t data[ns_board_v1_OtaAck_size];
} link_event_t;

esp_err_t link_gatt_init(void);

// Next event from the GATT callbacks, waiting up to wait ticks.
bool link_gatt_next_event(link_event_t *ev, TickType_t wait);

// Oldest Control request written by conn: copies it to out (LINK_CTL_MAX
// bytes) and frees its slot. False when there is none.
bool link_gatt_take_request(uint16_t conn, uint8_t *out, size_t *len);
