// Board clock: monotonic time since boot, and Unix time once a phone has
// set it (link_internal.h).

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "link_internal.h"

static portMUX_TYPE s_clock_mux = portMUX_INITIALIZER_UNLOCKED;
static int64_t s_offset_ms;
static bool s_time_synced;

uint64_t link_mono_ms(void)
{
    return (uint64_t)(esp_timer_get_time() / 1000);
}

uint64_t link_board_time_ms(uint64_t mono_ms, bool *synced)
{
    taskENTER_CRITICAL(&s_clock_mux);
    int64_t offset = s_offset_ms;
    bool is_synced = s_time_synced;
    taskEXIT_CRITICAL(&s_clock_mux);
    if (synced != NULL) {
        *synced = is_synced;
    }
    return is_synced ? (uint64_t)((int64_t)mono_ms + offset) : mono_ms;
}

void link_clock_set_unix(uint64_t unix_ms)
{
    int64_t offset = (int64_t)unix_ms - (int64_t)link_mono_ms();
    taskENTER_CRITICAL(&s_clock_mux);
    s_offset_ms = offset;
    s_time_synced = true;
    taskEXIT_CRITICAL(&s_clock_mux);
}
