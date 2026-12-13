// The raw frame sink and ring (Raw characteristic, protocol.md section 9).
// Same rules as the record sink: producers hold the sink lock only to encode
// and copy one frame, so they never wait for BLE.

#include "freertos/FreeRTOS.h"
#include "link_frame.h"
#include "link_internal.h"
#include "link_ring.h"
#include "pb_encode.h"

#define DEFAULT_FIT_MTU 185
// Entries a build call may drop under the lock before it lets producers in.
#define MAX_DISCARDS 16
// RawFrame fields other than data take at most this many bytes encoded.
#define RAW_OVERHEAD 64

// Encode and copy buffers are the sink's shared ones (link_sink_scratch), used
// under the sink lock.
static link_ring_t s_ring;
static uint32_t s_lost;                // too large to queue or send, or lost after the ring
static volatile uint32_t s_lost_ext;   // link_count_raw_dropped, one caller task
static volatile uint16_t s_fit_mtu = DEFAULT_FIT_MTU;
static volatile bool s_listener;

void link_sink_raw_init(uint8_t *buf, size_t size)
{
    link_ring_init(&s_ring, buf, size);
}

bool link_submit_raw(const ns_board_v1_RawFrame *frame)
{
    link_sink_lock();
    ns_board_v1_RawFrame *copy = &link_sink_scratch()->raw;
    *copy = *frame;
    bool synced;
    uint64_t mono_ms = copy->board_time_us / 1000;
    copy->board_time_us += (link_board_time_ms(mono_ms, &synced) - mono_ms) * 1000;
    copy->time_synced = synced;
    uint8_t *buf = link_sink_encode_buf();
    pb_ostream_t os = pb_ostream_from_buffer(buf, LINK_FRAME_MAX);
    bool ok = pb_encode(&os, ns_board_v1_RawFrame_fields, copy) &&
              link_ring_push(&s_ring, 0, buf, os.bytes_written) >= 0;
    if (!ok) {
        s_lost++;
    }
    link_sink_unlock();
    return ok;
}

void link_count_raw_dropped(uint32_t n)
{
    s_lost_ext += n;
}

void link_sink_set_raw_listener(bool listening)
{
    s_listener = listening;
}

bool link_raw_wanted(void)
{
    return s_listener && s_ring.cap > 0 && link_control_raw_enabled();
}

void link_sink_raw_fit(uint16_t mtu)
{
    s_fit_mtu = mtu;
}

uint32_t link_raw_snaplen(void)
{
    ns_board_v1_Configure cfg;
    link_get_config(&cfg);
    size_t room = link_frame_max_message(link_frame_payload(s_fit_mtu));
    uint32_t fit = room > RAW_OVERHEAD ? (uint32_t)(room - RAW_OVERHEAD) : 0;
    uint32_t snap = 512;
    if (cfg.raw_snaplen != 0 && cfg.raw_snaplen < snap) {
        snap = cfg.raw_snaplen;
    }
    return snap < fit ? snap : fit;
}

size_t link_sink_build_raw(uint8_t *buf, size_t payload, int *count)
{
    size_t max = link_frame_max_message(payload);
    link_frame_t f;
    link_frame_init(&f, buf, payload, 0);
    uint8_t tag;
    size_t len;
    int discards = 0;
    link_sink_lock();
    uint8_t *copy = link_sink_encode_buf();
    while (link_ring_peek(&s_ring, &tag, &len)) {
        if (len > max) {
            link_ring_discard(&s_ring);
            s_lost++;
            if (++discards >= MAX_DISCARDS) {
                break;
            }
            continue;
        }
        if (f.len + link_varint_size((uint32_t)len) + len > payload) {
            break;
        }
        link_ring_pop(&s_ring, copy, LINK_FRAME_MAX, &tag);
        link_frame_add(&f, copy, len);
    }
    link_sink_unlock();
    *count = f.count;
    return f.count > 0 ? f.len : 0;
}

void link_sink_clear_raw(void)
{
    link_sink_lock();
    link_ring_clear(&s_ring);
    link_sink_unlock();
}

void link_sink_raw_lost(uint32_t n)
{
    link_sink_lock();
    s_lost += n;
    link_sink_unlock();
}

uint32_t link_sink_raw_dropped(void)
{
    return s_ring.dropped + s_lost + s_lost_ext;  // caller holds the sink lock
}
