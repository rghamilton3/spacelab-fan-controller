// TI TMP117 ±0.1 °C I2C temperature sensor (SparkFun Qwiic breakout).
//
// Minimal driver: identify the part by its device-ID register, then read the
// 16-bit signed result register. The TMP117 free-runs in continuous-conversion
// mode out of reset, so reads need no configuration or triggering.

#include "tmp117.h"

#include <stdlib.h>

#include "esp_check.h"
#include "esp_log.h"

static const char *TAG = "tmp117";

#define TMP117_REG_TEMP_RESULT 0x00
#define TMP117_REG_DEVICE_ID   0x0F
#define TMP117_DEVICE_ID       0x0117       // low 12 bits of reg 0x0F
#define TMP117_LSB_C           0.0078125f   // 1 LSB = 1/128 °C
#define TMP117_SCL_HZ          400000       // TMP117 supports up to 400 kHz
#define TMP117_TIMEOUT_MS      100

struct tmp117_dev_t {
    i2c_master_dev_handle_t i2c;
};

// Reads a big-endian 16-bit register (write pointer, repeated-start, read 2).
static esp_err_t read_reg16(tmp117_handle_t dev, uint8_t reg, uint16_t *val)
{
    uint8_t rx[2];
    ESP_RETURN_ON_ERROR(
        i2c_master_transmit_receive(dev->i2c, &reg, 1, rx, sizeof(rx), TMP117_TIMEOUT_MS),
        TAG, "read reg 0x%02x failed", reg);
    *val = ((uint16_t)rx[0] << 8) | rx[1];
    return ESP_OK;
}

esp_err_t tmp117_init(i2c_master_bus_handle_t bus, uint8_t addr, tmp117_handle_t *out)
{
    ESP_RETURN_ON_FALSE(bus != NULL && out != NULL, ESP_ERR_INVALID_ARG, TAG, "bad args");

    tmp117_handle_t dev = calloc(1, sizeof(*dev));
    ESP_RETURN_ON_FALSE(dev != NULL, ESP_ERR_NO_MEM, TAG, "no mem");

    const i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = TMP117_SCL_HZ,
    };
    esp_err_t err = i2c_master_bus_add_device(bus, &dev_cfg, &dev->i2c);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "add device 0x%02x failed: %s", addr, esp_err_to_name(err));
        free(dev);
        return err;
    }

    uint16_t id = 0;
    err = read_reg16(dev, TMP117_REG_DEVICE_ID, &id);
    if (err != ESP_OK || (id & 0x0FFF) != TMP117_DEVICE_ID) {
        ESP_LOGE(TAG, "no TMP117 at 0x%02x (id read=0x%04x, want 0x%03x, err=%s)",
                 addr, id, TMP117_DEVICE_ID, esp_err_to_name(err));
        i2c_master_bus_rm_device(dev->i2c);
        free(dev);
        return ESP_ERR_NOT_FOUND;
    }

    ESP_LOGI(TAG, "TMP117 found at 0x%02x (id=0x%04x)", addr, id);
    *out = dev;
    return ESP_OK;
}

esp_err_t tmp117_read_celsius(tmp117_handle_t dev, float *celsius)
{
    ESP_RETURN_ON_FALSE(dev != NULL && celsius != NULL, ESP_ERR_INVALID_ARG, TAG, "bad args");

    uint16_t raw;
    ESP_RETURN_ON_ERROR(read_reg16(dev, TMP117_REG_TEMP_RESULT, &raw), TAG, "temp read failed");

    *celsius = (int16_t)raw * TMP117_LSB_C;
    return ESP_OK;
}
