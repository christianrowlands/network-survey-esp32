// ST7789 170 x 320 panel on SPI (LILYGO T-Display C5), its AW9364 backlight
// and the LVGL display driver. The init commands after the IDF driver's own
// are the panel tuning from LILYGO's factory firmware.

#include "display_internal.h"

#include <stdatomic.h>

#include "display_seq.h"

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_st7789.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "sdkconfig.h"

static const char *TAG = "lcd";

#define LCD_HOST SPI2_HOST
#define LCD_PCLK_HZ (40 * 1000 * 1000)
#define LCD_X_GAP 35  // 170 columns centered in the controller's 240
#define BUF_LINES 40
#define AW9364_STEPS 16
#define AW9364_RESET_US 3000  // EN low over 2.5 ms: off, and full current at the next high
#define ST7789_CMD_SLPIN 0x10
#define ST7789_CMD_SLPOUT 0x11
#define SLEEP_SETTLE_US 5000    // after sleep in or out, before the next command
#define SLEEP_TOGGLE_US 120000  // between sleep out and sleep in, either way
#define AWAKE_WAIT_US 100000    // what the IDF driver waited after sleep out

static esp_lcd_panel_io_handle_t s_io;
static esp_lcd_panel_handle_t s_panel;
static lv_display_t *s_disp;
static uint8_t s_step;          // current AW9364 step, 0 = off
static int64_t s_bl_low_us;     // when EN last went low
static bool s_asleep;           // the panel is in sleep in mode
static int64_t s_sleep_cmd_us;  // when the last sleep in or out went out
// Chunks handed to the panel (display task only) and chunks the SPI done
// interrupt has completed. Each chunk completes exactly once, from its own
// interrupt (or from flush when nothing was queued), so a late interrupt
// only brings s_done up to date and never completes the next chunk.
static uint32_t s_sent;
static _Atomic uint32_t s_done;
static SemaphoreHandle_t s_dma_done;
static bool s_ready;  // display_lcd_init has run: the wake screen may bring it up early

// A chunk of 40 lines takes under 2 ms at 40 MHz. Far past that, flush_wait
// stops waiting for the done interrupt and lets LVGL go on. This only keeps
// flush_wait itself from hanging: esp_lcd drains every queued transfer with
// portMAX_DELAY before the next command, so a transfer that is truly lost
// still blocks the next draw_bitmap.
#define FLUSH_TIMEOUT_MS 500

typedef struct {
    uint8_t cmd;
    uint8_t len;
    uint8_t data[14];
} lcd_cmd_t;

static const lcd_cmd_t PANEL_TUNING[] = {
    {0xB2, 5, {0x0B, 0x0B, 0x00, 0x33, 0x33}},  // porch
    {0xB7, 1, {0x75}},                          // gate control
    {0xBB, 1, {0x28}},                          // VCOM
    {0xC0, 1, {0x2C}},
    {0xC2, 1, {0x01}},
    {0xC3, 1, {0x1F}},
    {0xC6, 1, {0x13}},  // frame rate
    {0xD0, 1, {0xA7}},
    {0xD0, 2, {0xA4, 0xA1}},  // power control
    {0xD6, 1, {0xA1}},
    {0xE0, 14, {0xF0, 0x05, 0x0A, 0x06, 0x06, 0x03, 0x2B, 0x32, 0x43, 0x36, 0x11, 0x10, 0x2B, 0x32}},
    {0xE1, 14, {0xF0, 0x08, 0x0C, 0x0B, 0x09, 0x24, 0x2B, 0x22, 0x43, 0x38, 0x15, 0x16, 0x2F, 0x37}},
};

// Blocks until esp_timer reaches t_us (or a little later when a higher
// priority task runs): whole ticks with vTaskDelay, the rest (under one tick)
// with a busy wait. FreeRTOS ticks are 10 ms here, too coarse for the panel's
// 5 ms rule on their own.
static void wait_until_us(int64_t t_us)
{
    const int64_t tick_us = (int64_t)portTICK_PERIOD_MS * 1000;
    for (;;) {
        int64_t left = t_us - esp_timer_get_time();
        if (left <= 0) {
            return;
        }
        if (left >= tick_us) {
            // n ticks block for between n - 1 and n tick periods: never late.
            vTaskDelay((TickType_t)(left / tick_us));
        } else {
            esp_rom_delay_us((uint32_t)left);
        }
    }
}

// The backlight driver (AW9364) starts at full current (step 16) when EN goes
// high after being low for over 2.5 ms, and drops one step per short low
// pulse. Each pulse is a few microseconds, far too short to see.
static void backlight_pulses(int n)
{
    int gpio = CONFIG_NS_DISPLAY_BACKLIGHT_GPIO;
    static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
    for (int i = 0; i < n; i++) {
        taskENTER_CRITICAL(&mux);
        gpio_set_level(gpio, 0);
        esp_rom_delay_us(2);
        gpio_set_level(gpio, 1);
        taskEXIT_CRITICAL(&mux);
        esp_rom_delay_us(2);
    }
}

static void backlight_off(void)
{
    gpio_set_level(CONFIG_NS_DISPLAY_BACKLIGHT_GPIO, 0);
    s_bl_low_us = esp_timer_get_time();
    s_step = 0;
}

void display_lcd_backlight_level(uint8_t step)
{
    if (step > AW9364_STEPS) {
        step = AW9364_STEPS;
    }
    if (step == s_step) {
        return;
    }
    if (step == 0) {
        backlight_off();
        return;
    }
    if (s_step != 0 && step < s_step) {
        backlight_pulses(s_step - step);  // dimmer: count down from here
        s_step = step;
        return;
    }
    // Brighter, or on from off: the step counter only goes down, so restart
    // from full. Starting from a known state also clears any miscounted pulse.
    // From on, this is a 3 ms dark gap; from off, EN has usually been low for
    // far longer already.
    if (s_step != 0) {
        backlight_off();
    }
    wait_until_us(s_bl_low_us + AW9364_RESET_US);
    gpio_set_level(CONFIG_NS_DISPLAY_BACKLIGHT_GPIO, 1);
    esp_rom_delay_us(40);
    backlight_pulses(AW9364_STEPS - step);
    s_step = step;
}

uint8_t display_lcd_backlight_step(void)
{
    return s_step;
}

void display_lcd_backlight(bool on)
{
    display_lcd_backlight_level(on ? CONFIG_NS_DISPLAY_BRIGHTNESS : 0);
}

// Raw sleep in or out. The ST7789 needs 120 ms between sleep out and sleep in
// (either way) and 5 ms after either before the next command; both are
// enforced here, so callers can toggle as fast as they like.
static void panel_sleep(bool sleep)
{
    if (sleep == s_asleep) {
        return;
    }
    wait_until_us(s_sleep_cmd_us + SLEEP_TOGGLE_US);
    esp_lcd_panel_io_tx_param(s_io, sleep ? ST7789_CMD_SLPIN : ST7789_CMD_SLPOUT, NULL, 0);
    s_sleep_cmd_us = esp_timer_get_time();
    s_asleep = sleep;
    wait_until_us(s_sleep_cmd_us + SLEEP_SETTLE_US);
}

void display_lcd_flash_sleep(bool sleep)
{
    panel_sleep(sleep);
}

void display_lcd_panel_awake(bool awake)
{
    if (awake) {
        // Panel memory may still hold the heartbeat frame: put the status
        // screen back and redraw it in full before the backlight comes on.
        display_heartbeat_leave();
    }
    bool changed = awake == s_asleep;
    panel_sleep(!awake);
    if (changed && awake) {
        // As the IDF driver did: let the panel settle before the first frame.
        wait_until_us(s_sleep_cmd_us + AWAKE_WAIT_US);
    }
}

// Drives a pin as a plain output at level. The level goes first, so a pin
// that was not an output yet does not glitch to 0. On a pin still held from
// deep sleep this only sets up what it drives once released.
static void drive_output(int gpio, int level)
{
    gpio_set_level(gpio, level);
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << gpio,
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config(&io);
}

void display_lcd_show_now(void)
{
    lv_refr_now(s_disp);  // into panel memory, still asleep if it was
    bool waking = s_asleep;
    panel_sleep(false);
    if (waking) {
        wait_until_us(s_sleep_cmd_us + AWAKE_WAIT_US);
    }
    display_lcd_backlight(true);
}

void display_lcd_prepare_deep_sleep(void)
{
    display_lcd_backlight_level(0);
    panel_sleep(true);
    // Hold the pins through deep sleep (the C5 holds single digital pads):
    // a floating EN would light or half-light the backlight, and a floating
    // reset could wake the panel out of sleep in. display_lcd_init releases
    // them at the next boot.
    gpio_set_level(CONFIG_NS_DISPLAY_BACKLIGHT_GPIO, 0);
    gpio_hold_en(CONFIG_NS_DISPLAY_BACKLIGHT_GPIO);
    if (CONFIG_NS_DISPLAY_RST_GPIO >= 0) {
        gpio_set_level(CONFIG_NS_DISPLAY_RST_GPIO, 1);
        gpio_hold_en(CONFIG_NS_DISPLAY_RST_GPIO);
    }
    // Chip select high too (taken back from the SPI bus): with it floating,
    // noise on the clock and data lines could reach the sleeping panel.
    if (CONFIG_NS_DISPLAY_CS_GPIO >= 0) {
        drive_output(CONFIG_NS_DISPLAY_CS_GPIO, 1);
        gpio_hold_en(CONFIG_NS_DISPLAY_CS_GPIO);
    }
}

// SPI completes color transfers in order, with one done callback per
// transfer (esp_lcd sets it on the last segment only), so counting is exact.
// No lv_display_flush_ready here: with a flush_wait_cb, LVGL 9.2 clears its
// flushing flag itself once flush_wait returns (lv_refr.c, wait_for_flushing).
// Check that again if LVGL is upgraded.
static bool on_color_done(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *edata, void *ctx)
{
    (void)io;
    (void)edata;
    (void)ctx;
    BaseType_t woken = pdFALSE;
    atomic_fetch_add(&s_done, 1);
    xSemaphoreGiveFromISR(s_dma_done, &woken);
    return woken == pdTRUE;
}

// LVGL calls this instead of spinning until a chunk is sent; it must return
// only when the transfer is done. On the timeout it returns without touching
// s_done: if the interrupt comes late it completes its own chunk, and the
// next chunk still waits for its own. Setting s_done = s_sent here would
// bring back the double completion.
static void flush_wait(lv_display_t *disp)
{
    (void)disp;
    int64_t give_up_us = esp_timer_get_time() + (int64_t)FLUSH_TIMEOUT_MS * 1000;
    while (display_seq_before(atomic_load(&s_done), s_sent)) {
        xSemaphoreTake(s_dma_done, pdMS_TO_TICKS(20));
        if (display_seq_before(atomic_load(&s_done), s_sent) && esp_timer_get_time() >= give_up_us) {
            ESP_LOGE(TAG, "no flush done after %d ms: chunk dropped", FLUSH_TIMEOUT_MS);
            return;
        }
    }
}

static void flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px)
{
    (void)disp;
    lv_draw_sw_rgb565_swap(px, lv_area_get_size(area));  // the panel takes big endian
    s_sent++;
    if (esp_lcd_panel_draw_bitmap(s_panel, area->x1, area->y1, area->x2 + 1, area->y2 + 1, px) != ESP_OK) {
        atomic_fetch_add(&s_done, 1);  // nothing queued, so no done interrupt will come
    }
}

static uint32_t tick_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static esp_err_t panel_init(void)
{
    spi_bus_config_t bus = {
        .mosi_io_num = CONFIG_NS_DISPLAY_MOSI_GPIO,
        .miso_io_num = -1,
        .sclk_io_num = CONFIG_NS_DISPLAY_SCLK_GPIO,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = DISPLAY_W * BUF_LINES * 2,
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(LCD_HOST, &bus, SPI_DMA_CH_AUTO), TAG, "spi bus");
    esp_lcd_panel_io_spi_config_t io_cfg = {
        .dc_gpio_num = CONFIG_NS_DISPLAY_DC_GPIO,
        .cs_gpio_num = CONFIG_NS_DISPLAY_CS_GPIO,
        .pclk_hz = LCD_PCLK_HZ,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .spi_mode = 0,
        .trans_queue_depth = 10,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_cfg, &s_io), TAG,
                        "panel io");
    esp_lcd_panel_dev_config_t dev = {
        .reset_gpio_num = CONFIG_NS_DISPLAY_RST_GPIO,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_st7789(s_io, &dev, &s_panel), TAG, "st7789");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(s_panel), TAG, "reset");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(s_panel), TAG, "init");
    for (size_t i = 0; i < sizeof(PANEL_TUNING) / sizeof(PANEL_TUNING[0]); i++) {
        esp_lcd_panel_io_tx_param(s_io, PANEL_TUNING[i].cmd, PANEL_TUNING[i].data, PANEL_TUNING[i].len);
    }
    esp_lcd_panel_invert_color(s_panel, true);
    esp_lcd_panel_set_gap(s_panel, LCD_X_GAP, 0);
    // Seen on hardware: no mirroring gives portrait with USB-C at the bottom.
    // Mirroring both axes turns it 180 degrees.
#if CONFIG_NS_DISPLAY_FLIP
    esp_lcd_panel_mirror(s_panel, true, true);
#else
    esp_lcd_panel_mirror(s_panel, false, false);
#endif
    esp_lcd_panel_disp_on_off(s_panel, true);
    // The IDF driver's init sent sleep out and then waited 100 ms. Asleep
    // until display.c has the first frame ready.
    s_asleep = false;
    s_sleep_cmd_us = esp_timer_get_time() - AWAKE_WAIT_US;
    panel_sleep(true);
    return ESP_OK;
}

esp_err_t display_lcd_init(void)
{
    if (s_ready) {
        return ESP_OK;
    }
    gpio_config_t bl = {
        .pin_bit_mask = 1ULL << CONFIG_NS_DISPLAY_BACKLIGHT_GPIO,
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&bl), TAG, "backlight gpio");
    backlight_off();
    // After a soft-off (deep sleep) these pins are still held. Release each
    // only once it is set up to drive its held level, so a released pad does
    // not fall back to a floating input: the backlight low, so it cannot
    // flash on; reset and chip select high, until the driver takes them.
    gpio_hold_dis(CONFIG_NS_DISPLAY_BACKLIGHT_GPIO);
    if (CONFIG_NS_DISPLAY_RST_GPIO >= 0) {
        drive_output(CONFIG_NS_DISPLAY_RST_GPIO, 1);
        gpio_hold_dis(CONFIG_NS_DISPLAY_RST_GPIO);
    }
    if (CONFIG_NS_DISPLAY_CS_GPIO >= 0) {
        drive_output(CONFIG_NS_DISPLAY_CS_GPIO, 1);
        gpio_hold_dis(CONFIG_NS_DISPLAY_CS_GPIO);
    }
    ESP_RETURN_ON_ERROR(panel_init(), TAG, "panel");

    lv_init();
    lv_tick_set_cb(tick_ms);
    s_disp = lv_display_create(DISPLAY_W, DISPLAY_H);
    ESP_RETURN_ON_FALSE(s_disp != NULL, ESP_ERR_NO_MEM, TAG, "lv display");
    size_t bytes = DISPLAY_W * BUF_LINES * 2;
    void *b1 = heap_caps_malloc(bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    void *b2 = heap_caps_malloc(bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    ESP_RETURN_ON_FALSE(b1 != NULL && b2 != NULL, ESP_ERR_NO_MEM, TAG, "draw buffers");
    lv_display_set_color_format(s_disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(s_disp, b1, b2, bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(s_disp, flush);
    s_dma_done = xSemaphoreCreateBinary();
    ESP_RETURN_ON_FALSE(s_dma_done != NULL, ESP_ERR_NO_MEM, TAG, "flush semaphore");
    lv_display_set_flush_wait_cb(s_disp, flush_wait);
    const esp_lcd_panel_io_callbacks_t cbs = {.on_color_trans_done = on_color_done};
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_register_event_callbacks(s_io, &cbs, s_disp), TAG, "io callbacks");
    ESP_LOGI(TAG, "ST7789 %dx%d ready", DISPLAY_W, DISPLAY_H);
    s_ready = true;
    return ESP_OK;
}
