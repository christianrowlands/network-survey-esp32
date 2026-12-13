// Power trace (power_trace.h): a ring of the last TRACE_N events in one NVS
// blob, rewritten whole on every note.

#include "power_trace.h"

#include <string.h>

#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "power.h"

static const char *TAG = "ptrace";

#define TRACE_N 32
#define NS "ns_ptrace"
#define KEY "trail"

typedef struct {
    uint32_t uptime_s;
    uint16_t boot;
    uint8_t stage;
    uint8_t pad;
    uint32_t a;
    uint32_t b;
} pt_entry_t;

typedef struct {
    uint16_t boot;  // boots seen, the current one included
    uint16_t next;  // ring slot for the next note
    pt_entry_t e[TRACE_N];
} pt_trail_t;

static pt_trail_t s_trail;
static SemaphoreHandle_t s_lock;
static bool s_ready;
static uint32_t s_save_failures;  // saves failed in a row (under s_lock)

static const char *stage_name(uint8_t stage)
{
    switch (stage) {
    case PT_BOOT: return "boot";
    case PT_ALIVE: return "alive";
    case PT_WARN: return "auto-off warning";
    case PT_OFF_BEGIN: return "turn-off begins";
    case PT_OFF_PREPARED: return "turn-off prepared";
    case PT_SLEEP: return "deep sleep";
    }
    return "?";
}

static void log_entry(const pt_entry_t *e)
{
    ESP_LOGW(TAG, "  boot %u at %lu s: %s, a=0x%08lx b=0x%08lx", (unsigned)e->boot, (unsigned long)e->uptime_s,
             stage_name(e->stage), (unsigned long)e->a, (unsigned long)e->b);
}

// Returns the first failing step's error: open, write, then commit.
static esp_err_t save(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_blob(h, KEY, &s_trail, sizeof(s_trail));
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

// Under s_lock. A full or failing NVS stops the trail, so say so: on the
// first failure and then at each power of two (a few lines a day at one note
// every 5 minutes), and once when saving works again.
static void note_save_result(esp_err_t err)
{
    if (err != ESP_OK) {
        uint32_t n = ++s_save_failures;
        if ((n & (n - 1)) == 0) {
            ESP_LOGW(TAG, "trail not saved: %s (%lu failures)", esp_err_to_name(err), (unsigned long)n);
        }
    } else if (s_save_failures != 0) {
        ESP_LOGW(TAG, "trail saved again after %lu failures", (unsigned long)s_save_failures);
        s_save_failures = 0;
    }
}

void power_trace_boot(void)
{
    s_lock = xSemaphoreCreateMutex();
    nvs_handle_t h;
    size_t len = sizeof(s_trail);
    esp_err_t err = nvs_open(NS, NVS_READONLY, &h);
    bool ok = false;
    if (err == ESP_OK) {
        err = nvs_get_blob(h, KEY, &s_trail, &len);
        nvs_close(h);
        ok = err == ESP_OK && len == sizeof(s_trail) && s_trail.next < TRACE_N;
    }
    if (!ok) {
        // No log for "no trail yet" (the first boot, or a namespace without it).
        if (err == ESP_ERR_NVS_INVALID_LENGTH || (err == ESP_OK && len != sizeof(s_trail))) {
            ESP_LOGW(TAG, "stored trail discarded: size changed");
        } else if (err == ESP_OK) {
            ESP_LOGW(TAG, "stored trail discarded: corrupt");
        } else if (err != ESP_ERR_NVS_NOT_FOUND) {
            ESP_LOGW(TAG, "stored trail discarded: %s", esp_err_to_name(err));
        }
        memset(&s_trail, 0, sizeof(s_trail));
    } else {
        ESP_LOGW(TAG, "power trail before this boot (oldest first):");
        for (int i = 0; i < TRACE_N; i++) {
            const pt_entry_t *e = &s_trail.e[(s_trail.next + i) % TRACE_N];
            if (e->stage != 0) {
                log_entry(e);
            }
        }
    }
    s_trail.boot++;
    s_ready = true;
    esp_reset_reason_t rr = esp_reset_reason();
    uint32_t causes = esp_sleep_get_wakeup_causes();
    ESP_LOGW(TAG, "boot %u: reset reason %d, wake causes 0x%lx, off reason %s", (unsigned)s_trail.boot, (int)rr,
             (unsigned long)causes, power_reason_name(power_last_off_reason()));
    power_trace_note(PT_BOOT, (uint32_t)rr,
                     (causes & 0xFFFFu) | ((uint32_t)power_last_off_reason() << 16) |
                         ((power_wake_bumps() & 0xFFu) << 24));
}

void power_trace_note(pt_stage_t stage, uint32_t a, uint32_t b)
{
    if (!s_ready) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    pt_entry_t *e = &s_trail.e[s_trail.next];
    e->uptime_s = (uint32_t)(esp_timer_get_time() / 1000000);
    e->boot = s_trail.boot;
    e->stage = (uint8_t)stage;
    e->a = a;
    e->b = b;
    s_trail.next = (uint16_t)((s_trail.next + 1) % TRACE_N);
    note_save_result(save());
    xSemaphoreGive(s_lock);
    if (stage != PT_ALIVE) {
        ESP_LOGI(TAG, "noted %s a=0x%08lx b=0x%08lx", stage_name(stage), (unsigned long)a, (unsigned long)b);
    }
}
