#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Builds the rack-temperature screen on the active LVGL display: a "RACK TEMP"
// title and a large temperature readout that recolours by threshold. Call once,
// with the LVGL lock held (see lvgl_port_lock).
void ui_rack_init(void);

// Updates the temperature readout. `valid == false` shows a placeholder (e.g.
// while the sensor is missing or a read failed). Call with the LVGL lock held.
void ui_rack_set_temp(float celsius, bool valid);

#ifdef __cplusplus
}
#endif
