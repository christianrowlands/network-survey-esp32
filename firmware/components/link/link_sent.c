// Records delivered to the phone, for the screen: how many since the survey
// started and when the last ones went (64-bit, so under a lock).

#include "freertos/FreeRTOS.h"
#include "link_internal.h"

static portMUX_TYPE s_sent_mux = portMUX_INITIALIZER_UNLOCKED;
static uint64_t s_last_sent_ms;
static uint32_t s_records_sent;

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
