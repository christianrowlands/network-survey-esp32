// Board clock: monotonic time since boot, and Unix time once a phone (or,
// with no phone's SetTime since boot, a GPS fix) has set it (link_time.h).

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "link_internal.h"

static const char *TAG = "link";

static portMUX_TYPE s_clock_mux = portMUX_INITIALIZER_UNLOCKED;
static int64_t s_offset_ms;
static volatile link_clock_source_t s_source = LINK_CLOCK_NONE;

uint64_t link_mono_ms(void)
{
    return (uint64_t)(esp_timer_get_time() / 1000);
}

uint64_t link_board_time_ms(uint64_t mono_ms, bool *synced)
{
    taskENTER_CRITICAL(&s_clock_mux);
    int64_t offset = s_offset_ms;
    bool is_synced = s_source != LINK_CLOCK_NONE;
    taskEXIT_CRITICAL(&s_clock_mux);
    if (synced != NULL) {
        *synced = is_synced;
    }
    return is_synced ? (uint64_t)((int64_t)mono_ms + offset) : mono_ms;
}

link_clock_source_t link_clock_source(void)
{
    return s_source;
}

void link_clock_set_unix(uint64_t unix_ms)
{
    int64_t offset = (int64_t)unix_ms - (int64_t)link_mono_ms();
    taskENTER_CRITICAL(&s_clock_mux);
    s_offset_ms = offset;
    s_source = LINK_CLOCK_PHONE;
    taskEXIT_CRITICAL(&s_clock_mux);
}

void link_clock_set_gps(uint64_t unix_ms, uint64_t mono_ms)
{
    int64_t offset = (int64_t)unix_ms - (int64_t)mono_ms;
    bool set = false;
    taskENTER_CRITICAL(&s_clock_mux);
    if (s_source == LINK_CLOCK_NONE) {  // a SetTime meanwhile wins
        s_offset_ms = offset;
        s_source = LINK_CLOCK_GPS;
        set = true;
    }
    taskEXIT_CRITICAL(&s_clock_mux);
    if (set) {
        ESP_LOGI(TAG, "clock set from GPS (no SetTime since boot)");
    }
}
