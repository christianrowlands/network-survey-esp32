/*
 * Board marker: names the board model inside the app image, so a signed
 * image for one board is not mistaken for another board's with the same chip
 * (the three ESP32-C5 boards share chip ID 0x17).
 *
 * ESP-IDF places .rodata_custom_desc right after esp_app_desc_t at the start
 * of the first segment, so the marker sits at a fixed image offset: 24 (image
 * header) + 8 (segment header) + 256 (esp_app_desc_t) = 288. The release
 * signatures cover it like every other image byte, and sign_release.py
 * refuses an image whose marker is missing or names another board. Layout:
 * docs/release-manifest.md, "Board marker".
 */

#include <stdint.h>

#include "esp_app_desc.h"
#include "sdkconfig.h"

#define NS_BOARD_DESC_MAGIC 0x4442534EU /* bytes 'N','S','B','D' in flash */
#define NS_BOARD_DESC_VERSION 1

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t board_model; /* BoardModel value, CONFIG_NS_BOARD_MODEL */
    uint8_t reserved[24]; /* zero; later versions may use these */
} ns_board_desc_t;

_Static_assert(sizeof(ns_board_desc_t) == 32, "the board marker layout is fixed at 32 bytes");
/* The 24-byte image header and 8-byte segment header are fixed by the ROM. */
_Static_assert(sizeof(esp_app_desc_t) == 256, "the board marker must stay at image offset 288");
_Static_assert(CONFIG_NS_BOARD_MODEL >= 0 && CONFIG_NS_BOARD_MODEL <= UINT16_MAX, "BoardModel must fit in 16 bits");

/* Kept by "-u ns_board_desc" in CMakeLists.txt; nothing references it. */
__attribute__((section(".rodata_custom_desc"), used)) const ns_board_desc_t ns_board_desc = {
    .magic = NS_BOARD_DESC_MAGIC,
    .version = NS_BOARD_DESC_VERSION,
    .board_model = CONFIG_NS_BOARD_MODEL,
};
