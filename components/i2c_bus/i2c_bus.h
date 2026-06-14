#pragma once

#include "esp_err.h"
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

// Brings up the sensor I2C master bus on SENSOR_IIC_SDA / SENSOR_IIC_SCL (see
// pin_config.h), port 0, with internal pull-ups enabled. Separate from the
// on-board touch bus (IIC_SDA/SCL). Idempotent: a second call is a no-op and
// returns ESP_OK. Call once, then attach sensors (TMP117, ...) with
// i2c_master_bus_add_device(i2c_bus_handle(), ...).
esp_err_t i2c_bus_init(void);

// Handle to the shared bus (NULL before i2c_bus_init() succeeds).
i2c_master_bus_handle_t i2c_bus_handle(void);

#ifdef __cplusplus
}
#endif
