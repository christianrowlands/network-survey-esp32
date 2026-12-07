// Host render of every scenario with the firmware's own display_view.c and
// the model, on the real LVGL sources: make render. Writes <id>.png (3x,
// nearest neighbor) per scenario into the folder given, to compare with the
// approved reference renders by eye.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <zlib.h>

#include "display_view.h"
#include "lvgl.h"
#include "scenarios.h"

#define W 170
#define H 320
#define SCALE 3

static uint16_t s_fb[W * H];
static uint16_t s_draw_buf[W * H] __attribute__((aligned(64)));

static void flush_cb(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    const uint16_t *p = (const uint16_t *)px;
    for (int y = a->y1; y <= a->y2; y++) {
        for (int x = a->x1; x <= a->x2; x++) {
            s_fb[y * W + x] = *p++;
        }
    }
    lv_display_flush_ready(d);
}

static uint32_t tick_cb(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

static void put32(FILE *f, uint32_t v)
{
    uint8_t b[4] = {(uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v};
    fwrite(b, 1, 4, f);
}

static void chunk(FILE *f, const char *type, const uint8_t *data, uint32_t len)
{
    put32(f, len);
    fwrite(type, 1, 4, f);
    fwrite(data, 1, len, f);
    uLong crc = crc32(0, (const Bytef *)type, 4);
    crc = crc32(crc, data, len);
    put32(f, (uint32_t)crc);
}

static int write_png(const char *path)
{
    const int ow = W * SCALE, oh = H * SCALE, stride = 1 + ow * 3;
    uint8_t *raw = malloc((size_t)stride * oh);
    for (int y = 0; y < oh; y++) {
        uint8_t *row = raw + (size_t)y * stride;
        row[0] = 0;  // filter: none
        for (int x = 0; x < ow; x++) {
            uint16_t c = s_fb[(y / SCALE) * W + x / SCALE];
            uint8_t r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
            row[1 + x * 3] = (uint8_t)((r << 3) | (r >> 2));
            row[2 + x * 3] = (uint8_t)((g << 2) | (g >> 4));
            row[3 + x * 3] = (uint8_t)((b << 3) | (b >> 2));
        }
    }
    uLongf zlen = compressBound((uLong)stride * oh);
    uint8_t *z = malloc(zlen);
    compress(z, &zlen, raw, (uLong)stride * oh);
    FILE *f = fopen(path, "wb");
    if (f == NULL) {
        free(raw);
        free(z);
        return -1;
    }
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    fwrite(sig, 1, 8, f);
    uint8_t ihdr[13] = {0};
    for (int i = 0; i < 4; i++) {
        ihdr[i] = (uint8_t)(ow >> (24 - 8 * i));
        ihdr[4 + i] = (uint8_t)(oh >> (24 - 8 * i));
    }
    ihdr[8] = 8;  // bit depth
    ihdr[9] = 2;  // RGB
    chunk(f, "IHDR", ihdr, sizeof(ihdr));
    chunk(f, "IDAT", z, (uint32_t)zlen);
    chunk(f, "IEND", NULL, 0);
    fclose(f);
    free(raw);
    free(z);
    return 0;
}

int main(int argc, char **argv)
{
    const char *out = argc > 1 ? argv[1] : ".";
    lv_init();
    lv_tick_set_cb(tick_cb);
    lv_display_t *disp = lv_display_create(W, H);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(disp, s_draw_buf, NULL, sizeof(s_draw_buf), LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(disp, flush_cb);
    display_view_init();

    // One view object pool for all scenarios, as on the device: each frame
    // only changes what differs from the one before.
    for (int i = 0; i < SCENARIO_COUNT; i++) {
        dm_input_t in = scenario_input(&SCENARIOS[i]);
        dm_view_t view;
        dm_build(&in, SCENARIOS[i].page, &view);
        display_view_update(&view);
        lv_refr_now(disp);
        char path[1024];
        snprintf(path, sizeof(path), "%s/%s.png", out, SCENARIOS[i].id);
        if (write_png(path) != 0) {
            fprintf(stderr, "cannot write %s\n", path);
            return 1;
        }
        printf("%s\n", path);
    }
    return 0;
}
