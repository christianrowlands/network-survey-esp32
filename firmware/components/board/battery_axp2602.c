// X-Powers AXP2602 fuel gauge on I2C (LILYGO T-Display C5). Register map
// from LILYGO's AXP2602 driver: multi-byte values are big endian.

#include <string.h>

#include "board.h"
#include "driver/i2c_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static const char *TAG = "gauge";

#define AXP_ADDR 0x62
#define REG_CHIP_ID 0x00
#define REG_MODE 0x02  // bit 0: sleep
#define REG_VBAT 0x04  // 2 bytes, 14 bits, 1 mV
#define REG_TEMP 0x06  // int8, degrees C
#define REG_SOH 0x07   // percent
#define REG_SOC 0x08   // percent
#define REG_RSENSE 0x11  // bits 1:0: 10, 5, 20 or 40 mOhm
#define REG_CURRENT 0x14  // 2 bytes, signed, raw * 2.5 / Rsense mA, + charging
#define CHIP_ID 0x1C
#define TIMEOUT_MS 50
#define CACHE_MS 2000
#define RETRY_MS 10000      // after a failed read or init
#define INIT_ATTEMPTS 3     // then the gauge counts as not fitted
#define LOCK_WAIT_MS 20     // callers include the link task: never wait long
#define CHARGE_MA 5  // more than this into the battery counts as charging

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_dev;
static SemaphoreHandle_t s_lock;
static board_battery_t s_cache;
static bool s_cache_valid;
static int64_t s_next_read_ms;
static int s_rsense_mohm = 10;
static int s_init_failures;

static esp_err_t rd(uint8_t reg, uint8_t *buf, size_t len)
{
    return i2c_master_transmit_receive(s_dev, &reg, 1, buf, len, TIMEOUT_MS);
}

static void gauge_release(void)
{
    if (s_dev != NULL) {
        i2c_master_bus_rm_device(s_dev);
        s_dev = NULL;
    }
    if (s_bus != NULL) {
        i2c_del_master_bus(s_bus);
        s_bus = NULL;
    }
}

static esp_err_t gauge_init(void)
{
    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = -1,
        .sda_io_num = CONFIG_NS_BOARD_I2C_SDA_GPIO,
        .scl_io_num = CONFIG_NS_BOARD_I2C_SCL_GPIO,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus_cfg, &s_bus), TAG, "bus");
    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = AXP_ADDR,
        .scl_speed_hz = 400000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(s_bus, &dev_cfg, &s_dev), TAG, "device");
    uint8_t id = 0;
    ESP_RETURN_ON_ERROR(rd(REG_CHIP_ID, &id, 1), TAG, "no AXP2602 at 0x%02x", AXP_ADDR);
    if (id != CHIP_ID) {
        ESP_LOGW(TAG, "chip ID 0x%02x, expected 0x%02x", id, CHIP_ID);
    }
    uint8_t mode = 0;
    if (rd(REG_MODE, &mode, 1) == ESP_OK && (mode & 0x01)) {
        uint8_t wr[2] = {REG_MODE, (uint8_t)(mode & ~0x01)};
        i2c_master_transmit(s_dev, wr, sizeof(wr), TIMEOUT_MS);
        vTaskDelay(pdMS_TO_TICKS(350));  // gauge wake-up, as LILYGO's driver does
    }
    uint8_t rs = 0;
    if (rd(REG_RSENSE, &rs, 1) == ESP_OK) {
        static const int mohm[4] = {10, 5, 20, 40};
        s_rsense_mohm = mohm[rs & 0x03];
    }
    ESP_LOGI(TAG, "AXP2602 on SDA %d SCL %d, sense %d mOhm", CONFIG_NS_BOARD_I2C_SDA_GPIO,
             CONFIG_NS_BOARD_I2C_SCL_GPIO, s_rsense_mohm);
    return ESP_OK;
}

static esp_err_t gauge_read(board_battery_t *out)
{
    uint8_t v[2], cur[2], b;
    ESP_RETURN_ON_ERROR(rd(REG_VBAT, v, 2), TAG, "voltage");
    ESP_RETURN_ON_ERROR(rd(REG_CURRENT, cur, 2), TAG, "current");
    memset(out, 0, sizeof(*out));
    out->mv = ((uint32_t)(v[0] & 0x3F) << 8) | v[1];
    int16_t raw = (int16_t)((cur[0] << 8) | cur[1]);
    out->current_ma = raw * 5 / (2 * s_rsense_mohm);
    out->charging = out->current_ma > CHARGE_MA;
    out->percent = rd(REG_SOC, &b, 1) == ESP_OK && b <= 100 ? b : -1;
    out->health_percent = rd(REG_SOH, &b, 1) == ESP_OK && b <= 100 ? b : -1;
    out->temp_c = rd(REG_TEMP, &b, 1) == ESP_OK ? (int8_t)b : 0;
    return ESP_OK;
}

esp_err_t board_battery_read(board_battery_t *out)
{
    static portMUX_TYPE init_mux = portMUX_INITIALIZER_UNLOCKED;
    taskENTER_CRITICAL(&init_mux);
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutex();
    }
    taskEXIT_CRITICAL(&init_mux);
    if (s_lock == NULL) {
        return ESP_ERR_NO_MEM;
    }
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(LOCK_WAIT_MS)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;  // another task is reading; it will refresh the cache
    }
    esp_err_t err = ESP_OK;
    int64_t now = esp_timer_get_time() / 1000;
    if (s_init_failures >= INIT_ATTEMPTS) {
        err = ESP_ERR_NOT_FOUND;
    } else if (now >= s_next_read_ms) {
        if (s_dev == NULL && gauge_init() != ESP_OK) {
            gauge_release();
            s_init_failures++;
            err = ESP_ERR_NOT_FOUND;
        } else {
            err = gauge_read(&s_cache);
            s_cache_valid = err == ESP_OK;
        }
        s_next_read_ms = now + (err == ESP_OK ? CACHE_MS : RETRY_MS);
    } else if (!s_cache_valid) {
        err = ESP_ERR_INVALID_STATE;  // waiting to retry
    }
    if (err == ESP_OK) {
        *out = s_cache;
    }
    xSemaphoreGive(s_lock);
    return err;
}
