#pragma once

#include <stdint.h>

#include "esp_err.h"
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

// SparkFun Qwiic TMP117 default I2C address (ADDR pin tied to GND). The part
// also answers at 0x49/0x4A/0x4B depending on the ADDR strap.
#define TMP117_I2C_ADDR_DEFAULT 0x48

typedef struct tmp117_dev_t *tmp117_handle_t;

// Attaches a TMP117 at `addr` on the given I2C master bus and verifies its
// device-ID register. On success *out receives a handle for tmp117_read_celsius().
// Returns ESP_ERR_NOT_FOUND if nothing on the bus identifies as a TMP117.
esp_err_t tmp117_init(i2c_master_bus_handle_t bus, uint8_t addr, tmp117_handle_t *out);

// Reads the latest temperature in degrees Celsius. The TMP117 powers up in
// continuous-conversion mode, so this just reads the result register — no
// trigger needed.
esp_err_t tmp117_read_celsius(tmp117_handle_t dev, float *celsius);

#ifdef __cplusplus
}
#endif
