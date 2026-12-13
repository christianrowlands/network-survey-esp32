// Hello and the Records session it starts (docs/protocol.md sections 6 and
// 8), and the orphan policy (section 5, link_orphan.h): when a board that
// surveys with no bonded phone stops, whether it may overwrite stored records
// meanwhile, and whether it holds records for a phone after such a stop.
// Link task, except the getters.

#include <string.h>

#include "board.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "gatt_server.h"
#include "link_internal.h"
#include "link_orphan.h"
#include "sdkconfig.h"

static const char *TAG = "control";

#ifdef CONFIG_NS_ORPHAN_MAX_MIN
#define ORPHAN_MAX_S ((uint32_t)CONFIG_NS_ORPHAN_MAX_MIN * 60u)
#else
#define ORPHAN_MAX_S (240u * 60u)
#endif

static bool (*s_hello_confirm)(void);
static link_orphan_t s_orphan = {.since_ms = -1};
static link_orphan_phone_t s_phone;  // the last bonded phone's compatible Hello
static volatile uint32_t s_orphan_left_ms;
static volatile bool s_held;

// Not cached: the ring capacity is fixed once link_sink_init has run, and
// computing it each time cannot freeze a value read before then.
uint32_t link_session_orphan_max_s(void)
{
    return link_orphan_max_s(ORPHAN_MAX_S, link_sink_ring_capacity());
}

void link_set_hello_confirm_hook(bool (*confirm)(void))
{
    s_hello_confirm = confirm;
}

void link_session_hello(uint16_t conn, const ns_board_v1_Hello *hello, bool *hello_ok,
                        ns_board_v1_ControlResponse *resp)
{
    ns_board_v1_HelloResult *r = &resp->payload.hello;
    resp->which_payload = ns_board_v1_ControlResponse_hello_tag;
    r->protocol_major = ns_board_v1_ProtocolVersion_PROTOCOL_VERSION_MAJOR;
    r->protocol_minor = ns_board_v1_ProtocolVersion_PROTOCOL_VERSION_MINOR;
    r->compatible = hello->protocol_major == ns_board_v1_ProtocolVersion_PROTOCOL_VERSION_MAJOR;
    strlcpy(r->firmware_version, esp_app_get_description()->version, sizeof(r->firmware_version));
    if (r->compatible && s_hello_confirm != NULL) {
        r->ota_image_confirmed = s_hello_confirm();
    }
    *hello_ok = r->compatible;
    resp->result = r->compatible ? ns_board_v1_ResultCode_RESULT_CODE_OK
                                 : ns_board_v1_ResultCode_RESULT_CODE_INCOMPATIBLE;
    ESP_LOGI(TAG, "Hello from app %s, protocol %u.%u%s: %s", hello->app_version, (unsigned)hello->protocol_major,
             (unsigned)hello->protocol_minor, hello->records_ack ? ", acked Records" : "",
             r->compatible ? "compatible" : "incompatible");
    if (!r->compatible) {
        link_sink_session_end(conn);  // no Records on this connection
        return;
    }
    // Acked delivery is decided by records_ack alone, never by the minor.
    link_sink_session_begin(conn, hello, r);
    if (r->records_ack) {
        r->orphan_max_s = link_session_orphan_max_s();
    }
    if (gatt_server_link_bonded(conn)) {
        s_phone.acked = hello->records_ack;
        s_phone.window_s = hello->location_window_s;
    }
}

static const char *reason_name(ns_board_v1_StopReason why)
{
    switch (why) {
    case ns_board_v1_StopReason_STOP_REASON_ORPHAN_TIMEOUT:
        return "5 minutes";
    case ns_board_v1_StopReason_STOP_REASON_LOCATION_WINDOW:
        return "the oldest record reached the phone's location window";
    case ns_board_v1_StopReason_STOP_REASON_STORAGE_FULL:
        return "storage full of unacknowledged records";
    case ns_board_v1_StopReason_STOP_REASON_ORPHAN_LIMIT:
        return "hard limit";
    default:
        return "?";
    }
}

void link_session_tick(bool bonded_phone_connected)
{
    bool surveying = link_board_state() == ns_board_v1_BoardState_BOARD_STATE_SURVEYING;
    link_orphan_in_t in = {
        .surveying = surveying,
        .phone = bonded_phone_connected,
        .gps = board_gps_present(),
        .storage_full = link_sink_take_storage_full(),
        .oldest_ms = -1,
    };
    // Only the location window needs the oldest record's age (a decode), of
    // this survey's records only (link_sink_oldest_age_ms).
    if (surveying && !bonded_phone_connected && link_orphan_acked_rule(&s_phone) && !in.gps) {
        in.oldest_ms = link_sink_oldest_age_ms();
    }
    uint32_t left = 0;
    ns_board_v1_StopReason why =
        link_orphan_step(&s_orphan, &s_phone, &in, (int64_t)link_mono_ms(), link_session_orphan_max_s(), &left);
    if (why != ns_board_v1_StopReason_STOP_REASON_NONE) {
        ESP_LOGW(TAG, "no phone, stopping the survey: %s; %u records kept for the phone", reason_name(why),
                 (unsigned)link_sink_stored_records());
        link_control_stop(why);
    }
    link_sink_set_no_evict(link_orphan_no_evict(&s_orphan, &s_phone));
    s_orphan_left_ms = left;
    bool idle = link_board_state() == ns_board_v1_BoardState_BOARD_STATE_IDLE;
    s_held = link_orphan_holds(&s_phone, link_control_stop_reason(), idle, link_sink_stored_records());
}

uint32_t link_orphan_left_ms(void)
{
    return s_orphan_left_ms;
}

bool link_records_held(void)
{
    return s_held;
}
