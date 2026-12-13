// Memory for the record and raw rings. The record ring tries a ladder of
// PSRAM sizes (link_tune.h) and logs what it got, so a failed large
// allocation never silently becomes the much smaller internal ring. Short of
// internal RAM, both rings shrink rather than keep the link from starting.

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "link_internal.h"
#include "link_tune.h"
#include "sdkconfig.h"

static const char *TAG = "link";

#define RAW_RING_PSRAM (128 * 1024)
#define PSRAM_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define INTERNAL_CAPS (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)

#ifdef CONFIG_NS_LINK_RING_PSRAM_KB
#define RING_PSRAM_TOP ((size_t)CONFIG_NS_LINK_RING_PSRAM_KB * 1024)
#define PSRAM_RESERVE ((size_t)CONFIG_NS_LINK_PSRAM_RESERVE_KB * 1024)
#else
#define RING_PSRAM_TOP ((size_t)4 * 1024 * 1024)
#define PSRAM_RESERVE ((size_t)1024 * 1024)
#endif

static void log_psram(const char *when)
{
    ESP_LOGI(TAG, "PSRAM %s: %u KiB free, largest block %u KiB", when,
             (unsigned)(heap_caps_get_free_size(PSRAM_CAPS) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(PSRAM_CAPS) / 1024));
}

// Internal RAM sizes, largest first, 0-terminated.
static const size_t s_rec_internal[] = {24 * 1024, 16 * 1024, 8 * 1024, 0};
static const size_t s_raw_internal[] = {6 * 1024, 3 * 1024, 0};

// The first size of sizes that internal RAM can hold.
static uint8_t *alloc_internal(const size_t *sizes, const char *what, size_t *size)
{
    for (int i = 0; sizes[i] != 0; i++) {
        uint8_t *buf = heap_caps_malloc(sizes[i], INTERNAL_CAPS);
        if (buf != NULL) {
            *size = sizes[i];
            if (i > 0) {
                ESP_LOGW(TAG, "%s ring %u KiB of internal RAM, below the %u KiB wanted", what,
                         (unsigned)(sizes[i] / 1024), (unsigned)(sizes[0] / 1024));
            }
            return buf;
        }
    }
    *size = 0;
    return NULL;
}

uint8_t *link_alloc_raw_ring(size_t *size)
{
    uint8_t *buf = heap_caps_malloc(RAW_RING_PSRAM, PSRAM_CAPS);
    *size = RAW_RING_PSRAM;
    if (buf == NULL) {
        buf = alloc_internal(s_raw_internal, "raw", size);
    }
    return buf;
}

uint8_t *link_alloc_record_ring(size_t *size, bool *in_psram)
{
    bool have_psram = heap_caps_get_total_size(PSRAM_CAPS) > 0;
    if (have_psram) {
        log_psram("before the record ring");
    }
    for (int i = 0; have_psram; i++) {
        size_t want = link_ring_ladder(RING_PSRAM_TOP, i);
        if (want == 0) {
            break;
        }
        // Asked again each time: a failed malloc can leave the heap changed.
        if (!link_ring_fits(want, heap_caps_get_free_size(PSRAM_CAPS), heap_caps_get_largest_free_block(PSRAM_CAPS),
                            PSRAM_RESERVE)) {
            continue;
        }
        uint8_t *buf = heap_caps_malloc(want, PSRAM_CAPS);
        if (buf != NULL) {
            *size = want;
            *in_psram = true;
            log_psram("after the record ring");
            if (want < RING_PSRAM_TOP) {
                ESP_LOGW(TAG, "record ring %u KiB, below the %u KiB wanted", (unsigned)(want / 1024),
                         (unsigned)(RING_PSRAM_TOP / 1024));
            }
            return buf;
        }
    }
    if (have_psram) {
        ESP_LOGE(TAG, "no PSRAM block for a record ring of %u KiB or more (%u KiB kept free): internal ring",
                 (unsigned)(LINK_RING_MIN_PSRAM / 1024), (unsigned)(PSRAM_RESERVE / 1024));
    }
    *in_psram = false;
    return alloc_internal(s_rec_internal, "record", size);
}
