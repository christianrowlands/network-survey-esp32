// The record stream (docs/protocol.md section 8, "Acked delivery and resume"):
// rseq numbering of the record ring, the delivery session of the connection
// that receives Records, acked delivery with live-first catch-up, and the
// numbers Status and HelloResult report. Without acked delivery a record
// leaves the ring when it is built into a frame, oldest first (protocol 1.0).
//
// Not thread-safe: the caller holds the ring lock. Pure C, host tested in
// test/host/link_stream.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "link_frame.h"
#include "link_ring.h"

#ifdef __cplusplus
extern "C" {
#endif

// Ring entry tag bit: the record's times are Unix ms.
#define LINK_TAG_SYNCED 0x01
// While a backlog waits, live records wait up to this long to fill a frame
// (protocol.md: about 100 ms), so backlog frames fill the gaps between them.
#define LINK_LIVE_HOLD_MS 100
// Entries one build or seek call may walk past under the lock.
#define LINK_STREAM_SEEK_STEPS 512
// Records one build call may skip because they cannot be trimmed to fit.
#define LINK_STREAM_MAX_SKIPS 16

// Re-trims an encoded Record of len bytes so that it encodes in at most max
// bytes, writing it to out (LINK_FRAME_MAX bytes). Returns the new length, or
// 0 if it cannot be made to fit.
typedef size_t (*link_refit_t)(const uint8_t *rec, size_t len, size_t max, uint8_t *out);

typedef enum {
    LINK_STORE_OK,
    LINK_STORE_TOO_LARGE,  // dropped before getting an rseq (counted by the ring)
    LINK_STORE_FULL,       // no_evict and no room: dropped before getting an rseq
} link_store_t;

typedef struct {
    uint32_t resume_rseq;
    uint32_t first_available_rseq;
    uint32_t next_rseq;
} link_resume_t;

typedef struct {
    link_ring_t *ring;
    uint32_t (*random)(void);  // stream ids come from it
    link_refit_t refit;
    uint32_t stream_id;  // 0 until first used (link_stream_id)
    bool announce;       // a new stream_id no Status has carried yet: no acked Records
    uint32_t dropped;     // records the stream dropped itself (in dropped_records)
    uint32_t unnumbered;  // records dropped before they got an rseq, ring rejects included

    // Delivery session: the connection of the last compatible Hello.
    bool session;
    bool acked;
    uint16_t conn;
    uint32_t live_start;        // L: next_rseq at the Hello; backlog is below it
    uint32_t resume;            // first backlog rseq (the backlog cursor seeks to it)
    link_ring_cursor_t bl;      // next backlog record to send
    link_ring_cursor_t live;    // next live record to send
    link_ring_cursor_t lstart;  // at live_start, for the unsent byte count
    uint64_t live_since_ms;     // when the oldest unsent live record was stored

    // The current survey: its first record (link_stream_survey_started).
    // Records below it are held from an earlier survey.
    bool survey_on;
    link_ring_cursor_t survey;

    // The built Records frame not yet handed to the BLE stack.
    bool pend;
    bool pend_acked;  // built for acked delivery: its records are still stored
    bool pend_backlog;
    uint32_t pend_first;
    uint32_t pend_count;
    link_ring_cursor_t pend_at;

    // Copy and re-trim buffers. Only link_stream_build uses them, and keeps
    // nothing in them between calls: the caller may use both as scratch
    // under the same lock between calls (link_sink.c does).
    uint8_t rec[LINK_FRAME_MAX];
    uint8_t fit[LINK_FRAME_MAX];
} link_stream_t;

// random must not be NULL; refit may be (records too large are then skipped).
void link_stream_init(link_stream_t *s, link_ring_t *ring, uint32_t (*random)(void), link_refit_t refit);

// The stream's id, drawn from random on first use: at the first Hello at the
// latest (Status goes only to phones past Hello), when the radio is on and
// the hardware random number generator gives true random values (it may not
// at boot).
uint32_t link_stream_id(link_stream_t *s);

// A Status carrying stream id went out to every phone that takes Status (0:
// no phone takes it). After a restart in the middle of a connection, acked
// Records of the new stream wait for this (protocol.md section 8, "New
// stream on a connection").
static inline void link_stream_announced(link_stream_t *s, uint32_t id)
{
    if (id == 0 || id == s->stream_id) {
        s->announce = false;
    }
}

// Stores one encoded record. It gets rseq link_ring_next_rseq() unless it is
// dropped. no_evict (orphan policy): drop it rather than overwrite a stored
// record. Before the numbering would pass 0xFFFFFFFF the stream restarts: a
// new stream_id, rseq from 1, the stored records dropped and counted, and
// acked Records held until link_stream_announced.
link_store_t link_stream_store(link_stream_t *s, uint8_t tag, const uint8_t *rec, size_t len, bool no_evict,
                               uint64_t now_ms);

// A compatible Hello on conn starts its delivery session. acked is
// Hello.records_ack; hello_stream and resume_from are its stream_id and
// resume_from_rseq. Fills the HelloResult numbers. Then call
// link_stream_seek until it returns true (it walks the ring in steps). A
// Hello without acks on another connection leaves an acked session alone.
void link_stream_begin(link_stream_t *s, uint16_t conn, bool acked, uint32_t hello_stream, uint32_t resume_from,
                       uint64_t now_ms, link_resume_t *out);

// Moves the backlog cursor toward the resume point, at most max_steps
// entries. True once it is there.
bool link_stream_seek(link_stream_t *s, unsigned max_steps);

// conn disconnected: its session ends. A frame built for it with acked
// delivery is forgotten (its records are still stored).
void link_stream_end(link_stream_t *s, uint16_t conn);

// conn is the acked session's connection.
bool link_stream_acked(const link_stream_t *s, uint16_t conn);

// Builds one Records frame for conn into buf (sequence 0): live records
// first with acked delivery, else the oldest. Returns its length and record
// count, 0 when there is nothing to send now or a built frame is pending.
// A connection without acked delivery gets nothing while another one holds
// an acked session: its 1.0 path would take records out of the ring that
// the acked phone has not acknowledged.
size_t link_stream_build(link_stream_t *s, uint16_t conn, uint8_t *buf, size_t payload, uint64_t now_ms,
                         int *count);

// A built frame is waiting to be handed to the stack, and may go to conn.
// False also tells the caller to forget a frame it holds.
bool link_stream_pending_for(const link_stream_t *s, uint16_t conn);

// The stack accepted the pending frame. Returns its record count.
uint32_t link_stream_sent(link_stream_t *s);

// The pending frame will not be sent. With acked delivery its records are
// sent again; without, they are counted as dropped.
void link_stream_give_up(link_stream_t *s);

// AckRecords from conn. Frees up to max stored records of the stream up to
// through_rseq, sent or not (the phone's Skip acks records it never got).
// Returns how many it freed (call again while it returns max).
uint32_t link_stream_ack(link_stream_t *s, uint16_t conn, uint32_t stream_id, uint32_t through_rseq,
                         uint32_t max);

// Oldest stored rseq, never above the first record of a pending acked frame.
uint32_t link_stream_first_available(const link_stream_t *s);

// Encoded bytes of stored records not yet sent on the session (all stored
// records without acked delivery). Entry headers are not counted.
size_t link_stream_unsent_bytes(link_stream_t *s);

// Nothing stored is waiting to be sent on the session.
bool link_stream_all_sent(link_stream_t *s);

// A survey started: records stored from now on belong to it. Records held
// from an earlier survey stay stored and are sent as before.
static inline void link_stream_survey_started(link_stream_t *s)
{
    link_ring_cursor_head(s->ring, &s->survey);
    s->survey_on = true;
}

// The oldest stored record of the current survey (any stored record before
// the first link_stream_survey_started). False when none is stored.
static inline bool link_stream_survey_oldest(link_stream_t *s, link_ring_cursor_t *out)
{
    if (s->survey_on) {
        link_ring_cursor_fix(s->ring, &s->survey);  // freed or evicted: the oldest
        *out = s->survey;
    } else {
        link_ring_cursor_tail(s->ring, out);
    }
    return out->rseq < link_ring_next_rseq(s->ring);
}

#ifdef __cplusplus
}
#endif
