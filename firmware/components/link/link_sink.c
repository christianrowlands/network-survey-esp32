// The record ring with its stream (link_stream.h: rseq, acked
// delivery, live first) and the record sink capture code calls. Producers
// hold the sink lock only to trim, encode and store one record, so they never
// wait for BLE; the link task holds it to build one frame or to free one step
// of acknowledged records. The raw ring (link_sink_raw.c) shares the lock.

#include <string.h>

#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "link_frame.h"
#include "link_internal.h"
#include "link_ring.h"
#include "link_stream.h"
#include "ns_proto_fit.h"
#include "pb_decode.h"
#include "pb_encode.h"

static const char *TAG = "link";

#define DEFAULT_FIT_MTU 185
// Records one lock hold may free for an AckRecords; the rest after a gap.
#define ACK_FREE_STEP 256

static SemaphoreHandle_t s_lock;
static link_ring_t s_ring;
static link_stream_t s_stream;
static uint8_t s_buf[LINK_FRAME_MAX];  // encode buffer, under s_lock
static uint32_t s_produced;
static uint32_t s_produced_seen;
static uint32_t s_unfit;  // could not be encoded or trimmed: dropped with no rseq
// Records frame payload that records are trimmed for (link_records_payload).
static volatile uint16_t s_fit_payload = DEFAULT_FIT_MTU - LINK_ATT_HEADER;
static volatile bool s_no_evict;      // orphan policy: drop rather than overwrite
static volatile bool s_storage_full;  // a record was dropped for s_no_evict
// Acked delivery is offered only with the record ring in PSRAM. The 24 KiB
// internal ring (C3, C6, S3 without PSRAM) holds seconds of a survey, and
// the acked rules stop a survey when it fills: such a board answers Hello
// without records_ack and keeps the protocol 1.0 behavior.
static bool s_acked_offered;

// Records delivered to the phone, for the screen (64-bit, so under a lock).
static portMUX_TYPE s_sent_mux = portMUX_INITIALIZER_UNLOCKED;
static uint64_t s_last_sent_ms;
static uint32_t s_records_sent;

void link_sink_lock(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
}

void link_sink_unlock(void)
{
    xSemaphoreGive(s_lock);
}

// ---------------------------------------------------------------------------
// Record sink (any task)

static uint64_t *record_time(ns_board_v1_Record *rec)
{
    switch (rec->which_kind) {
    case ns_board_v1_Record_ap_tag:
        return &rec->kind.ap.board_time_ms;
    case ns_board_v1_Record_client_tag:
        return &rec->kind.client.board_time_ms;
    case ns_board_v1_Record_probe_tag:
        return &rec->kind.probe.board_time_ms;
    case ns_board_v1_Record_ble_tag:
        return &rec->kind.ble.board_time_ms;
    case ns_board_v1_Record_gps_tag:
        return &rec->kind.gps.board_time_ms;
    default:
        return NULL;
    }
}

// A stored record trimmed again for a smaller frame (link_refit_t). Under
// s_lock, from link_stream_build.
static size_t refit(const uint8_t *rec, size_t len, size_t max, uint8_t *out)
{
    static ns_board_v1_Record r;
    pb_istream_t is = pb_istream_from_buffer(rec, len);
    if (!pb_decode(&is, ns_board_v1_Record_fields, &r) || !ns_proto_fit_record(&r, max)) {
        return 0;
    }
    pb_ostream_t os = pb_ostream_from_buffer(out, LINK_FRAME_MAX);
    return pb_encode(&os, ns_board_v1_Record_fields, &r) ? os.bytes_written : 0;
}

bool link_submit_record(const ns_board_v1_Record *rec)
{
    static ns_board_v1_Record copy;  // under s_lock
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_produced++;
    copy = *rec;
    uint64_t *t = record_time(&copy);
    bool encoded = false;
    link_store_t stored = LINK_STORE_TOO_LARGE;
    if (t != NULL) {
        bool synced;
        *t = link_board_time_ms(*t, &synced);
        pb_ostream_t os = pb_ostream_from_buffer(s_buf, sizeof(s_buf));
        encoded = ns_proto_fit_record(&copy, link_batch_max_record(s_fit_payload)) &&
                  pb_encode(&os, ns_board_v1_Record_fields, &copy);
        if (encoded) {
            uint32_t id = s_stream.stream_id;
            stored = link_stream_store(&s_stream, synced ? LINK_TAG_SYNCED : 0, s_buf, os.bytes_written,
                                       s_no_evict, link_mono_ms());
            if (s_stream.stream_id != id) {
                link_status_changed();  // a new stream: its Status now (link_stream_announced)
            }
        }
    }
    if (!encoded) {
        s_unfit++;
    }
    if (stored == LINK_STORE_FULL) {
        s_storage_full = true;
    }
    xSemaphoreGive(s_lock);
    return encoded && stored == LINK_STORE_OK;
}

void link_sink_set_fit(uint16_t mtu, size_t records_payload)
{
    link_sink_raw_fit(mtu);
    s_fit_payload = (uint16_t)records_payload;
}

// ---------------------------------------------------------------------------
// Record stream (link task)

void link_sink_session_begin(uint16_t conn, const ns_board_v1_Hello *hello, ns_board_v1_HelloResult *result)
{
    link_resume_t res;
    bool acked = hello->records_ack && s_acked_offered;
    if (hello->records_ack && !acked) {
        ESP_LOGI(TAG, "acked Records declined on %u: the record ring is in internal RAM", (unsigned)conn);
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    link_stream_begin(&s_stream, conn, acked, hello->stream_id, hello->resume_from_rseq, link_mono_ms(), &res);
    uint32_t id = link_stream_id(&s_stream);
    xSemaphoreGive(s_lock);
    // Walk to the resume point in steps, letting producers in between (an
    // eviction meanwhile only moves the cursor up).
    bool done;
    do {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        done = link_stream_seek(&s_stream, LINK_STREAM_SEEK_STEPS);
        xSemaphoreGive(s_lock);
    } while (!done);
    if (!acked) {
        return;
    }
    result->records_ack = true;
    result->stream_id = id;
    result->resume_rseq = res.resume_rseq;
    result->first_available_rseq = res.first_available_rseq;
    result->next_rseq = res.next_rseq;
    ESP_LOGI(TAG, "acked Records on %u: stream %08x, resume %u, stored %u to %u", (unsigned)conn,
             (unsigned)id, (unsigned)res.resume_rseq, (unsigned)res.first_available_rseq,
             (unsigned)(res.next_rseq - 1));
}

void link_sink_session_end(uint16_t conn)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    link_stream_end(&s_stream, conn);
    xSemaphoreGive(s_lock);
}

bool link_sink_session_acked(uint16_t conn)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool acked = link_stream_acked(&s_stream, conn);
    xSemaphoreGive(s_lock);
    return acked;
}

void link_sink_ack(uint16_t conn, const ns_board_v1_AckRecords *ack)
{
    uint32_t freed;
    do {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        freed = link_stream_ack(&s_stream, conn, ack->stream_id, ack->through_rseq, ACK_FREE_STEP);
        xSemaphoreGive(s_lock);
    } while (freed == ACK_FREE_STEP);
}

size_t link_sink_build_records(uint16_t conn, uint8_t *buf, size_t payload, int *count)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    size_t len = link_stream_build(&s_stream, conn, buf, payload, link_mono_ms(), count);
    xSemaphoreGive(s_lock);
    return len;
}

bool link_sink_records_pending_for(uint16_t conn)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool pending = link_stream_pending_for(&s_stream, conn);
    xSemaphoreGive(s_lock);
    return pending;
}

void link_sink_records_sent(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    uint32_t n = link_stream_sent(&s_stream);
    xSemaphoreGive(s_lock);
    link_sink_count_sent(n);
}

void link_sink_records_give_up(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    link_stream_give_up(&s_stream);
    xSemaphoreGive(s_lock);
}

bool link_sink_records_all_sent(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool done = link_stream_all_sent(&s_stream);
    xSemaphoreGive(s_lock);
    return done;
}

size_t link_sink_backlog_bytes(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    size_t n = link_stream_unsent_bytes(&s_stream);
    xSemaphoreGive(s_lock);
    return n;
}

size_t link_sink_ring_capacity(void)
{
    return s_ring.cap;  // set once at init
}

uint32_t link_sink_stored_records(void)
{
    return s_ring.entries;  // one aligned word: no lock needed to read
}

void link_sink_set_no_evict(bool on)
{
    s_no_evict = on;
}

bool link_sink_take_storage_full(void)
{
    bool full = s_storage_full;
    s_storage_full = false;
    return full;
}

void link_sink_survey_started(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    link_stream_survey_started(&s_stream);
    xSemaphoreGive(s_lock);
}

int64_t link_sink_oldest_age_ms(void)
{
    static uint8_t copy[LINK_FRAME_MAX];  // link task only
    static ns_board_v1_Record rec;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    link_ring_cursor_t c;
    uint8_t tag = 0;
    size_t len = 0;
    if (link_stream_survey_oldest(&s_stream, &c)) {  // this survey's records only
        len = link_ring_cursor_read(&s_ring, &c, copy, sizeof(copy), &tag);
    }
    xSemaphoreGive(s_lock);
    pb_istream_t is = pb_istream_from_buffer(copy, len);
    if (len == 0 || !pb_decode(&is, ns_board_v1_Record_fields, &rec)) {
        return -1;
    }
    uint64_t *t = record_time(&rec);
    if (t == NULL) {
        return -1;
    }
    // The record's time is Unix ms when its tag says so, else since boot.
    uint64_t mono = link_mono_ms();
    uint64_t now = (tag & LINK_TAG_SYNCED) != 0 ? link_board_time_ms(mono, NULL) : mono;
    return now > *t ? (int64_t)(now - *t) : 0;
}

// ---------------------------------------------------------------------------
// Counters

void link_sink_fill_status(ns_board_v1_BoardStatus *status)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    status->ring_fill_percent = link_ring_fill_percent(&s_ring);
    // An eviction counts even when the record was sent and only its ack is
    // in flight: the phone has it. The phone's rseq gaps are the true loss.
    status->dropped_records = s_ring.dropped + s_stream.dropped + s_unfit;
    status->dropped_unnumbered_records = s_stream.unnumbered + s_unfit;
    status->dropped_raw_frames = link_sink_raw_dropped();
    status->stream_id = link_stream_id(&s_stream);
    status->first_available_rseq = link_stream_first_available(&s_stream);
    status->next_rseq = link_ring_next_rseq(&s_ring);
    status->backlog_bytes = (uint32_t)link_stream_unsent_bytes(&s_stream);
    xSemaphoreGive(s_lock);
}

void link_sink_stream_announced(uint32_t stream_id)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    link_stream_announced(&s_stream, stream_id);
    xSemaphoreGive(s_lock);
}

uint8_t link_buffered_percent(void)
{
    if (s_lock == NULL) {
        return 0;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    uint8_t p = (uint8_t)link_ring_fill_percent(&s_ring);
    xSemaphoreGive(s_lock);
    return p;
}

uint32_t link_sink_take_produced(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    uint32_t n = s_produced - s_produced_seen;
    s_produced_seen = s_produced;
    xSemaphoreGive(s_lock);
    return n;
}

void link_sink_count_sent(uint32_t n)
{
    uint64_t now = link_mono_ms();
    taskENTER_CRITICAL(&s_sent_mux);
    s_last_sent_ms = now != 0 ? now : 1;
    s_records_sent += n;
    taskEXIT_CRITICAL(&s_sent_mux);
}

void link_sink_reset_sent(void)
{
    taskENTER_CRITICAL(&s_sent_mux);
    s_records_sent = 0;
    taskEXIT_CRITICAL(&s_sent_mux);
}

uint64_t link_last_sent_ms(void)
{
    taskENTER_CRITICAL(&s_sent_mux);
    uint64_t t = s_last_sent_ms;
    taskEXIT_CRITICAL(&s_sent_mux);
    return t;
}

uint32_t link_records_sent(void)
{
    return s_records_sent;  // one aligned word: no lock needed to read
}

// Stream ids: the hardware generator, with the microsecond time mixed in.
// The id is drawn at the first Hello (link_stream_id), when the radio is on
// and the generator is truly random; the time of that Hello varies from
// boot to boot as well.
static uint32_t stream_random(void)
{
    uint64_t t = (uint64_t)esp_timer_get_time();
    return esp_random() ^ (uint32_t)(t * 0x9E3779B97F4A7C15ull >> 32);
}

esp_err_t link_sink_init(void)
{
    // Raw first, so the record ring's PSRAM reserve (link_alloc.c) is left
    // for the modules that start after the link.
    size_t rec_size, raw_size;
    bool rec_psram;
    uint8_t *raw_buf = link_alloc_raw_ring(&raw_size);
    uint8_t *rec_buf = link_alloc_record_ring(&rec_size, &rec_psram);
    s_lock = xSemaphoreCreateMutex();
    if (rec_buf == NULL || raw_buf == NULL || s_lock == NULL) {
        ESP_LOGE(TAG, "no memory for the rings");
        return ESP_ERR_NO_MEM;
    }
    link_ring_init(&s_ring, rec_buf, rec_size);
    s_acked_offered = rec_psram;
    link_stream_init(&s_stream, &s_ring, stream_random, refit);
    link_sink_raw_init(raw_buf, raw_size);
    ESP_LOGI(TAG, "record ring %u KiB (%s), raw ring %u KiB", (unsigned)(rec_size / 1024),
             rec_psram ? "PSRAM" : "internal RAM", (unsigned)(raw_size / 1024));
    return ESP_OK;
}
