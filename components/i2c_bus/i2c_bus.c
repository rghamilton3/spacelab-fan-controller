// Sensor I2C master bus for the T-Encoder-Pro (ESP-IDF 6 i2c_master driver).
//
// Runs on the external Qwiic sensor pins (SENSOR_IIC_SDA/SCL), kept separate
// from the on-board touch bus (IIC_SDA/SCL on GPIO5/6). This component owns the
// bus handle so every sensor (TMP117, ...) hangs off one bus rather than each
// driver bringing up its own.

#include "i2c_bus.h"

#include "esp_check.h"
#include "esp_log.h"

#include "pin_config.h"

static const char *TAG = "i2c_bus";

static i2c_master_bus_handle_t s_bus;

esp_err_t i2c_bus_init(void)
{
    if (s_bus != NULL) {
        return ESP_OK;  // already up
    }

    const i2c_master_bus_config_t cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = I2C_NUM_0,
        .sda_io_num = SENSOR_IIC_SDA,
        .scl_io_num = SENSOR_IIC_SCL,
        .glitch_ignore_cnt = 7,
        .flags = {
            .enable_internal_pullup = true,
        },
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&cfg, &s_bus), TAG,
                        "i2c_new_master_bus failed");

    ESP_LOGI(TAG, "sensor I2C bus ready on port 0 (sda=%d scl=%d)",
             SENSOR_IIC_SDA, SENSOR_IIC_SCL);
    return ESP_OK;
}

i2c_master_bus_handle_t i2c_bus_handle(void)
{
    return s_bus;
}
