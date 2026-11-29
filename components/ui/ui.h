#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Builds the dashboard screen on the active LVGL display: a "RACK TEMP" block
// (temperature readout that recolours by threshold) above a large "FAN" speed
// percentage — the value the knob drives — with the measured RPM beneath it.
// Call once, with the LVGL lock held (see lvgl_port_lock).
void ui_rack_init(void);

// Updates the temperature readout. `valid == false` shows a placeholder (e.g.
// while the sensor is missing or a read failed). Call with the LVGL lock held.
void ui_rack_set_temp(float celsius, bool valid);

// Updates the commanded fan-speed percentage (clamped to [0, 100]). This is the
// duty the encoder sets, not a measurement. Call with the LVGL lock held.
void ui_rack_set_duty(float percent);

// Updates the fan RPM readout. `valid == false` shows a placeholder (e.g. before
// the first measurement or after a tach read failed). A valid 0 RPM is shown in
// the stalled colour. Call with the LVGL lock held.
void ui_rack_set_rpm(float rpm, bool valid);

// Updates the control-mode line under the fan speed, e.g. "AUTO · NAS CPU" or
// "MANUAL 29m". Call with the LVGL lock held.
void ui_rack_set_mode(const char *text, bool manual);

// Updates the NAS line at the bottom. `valid == false` shows "NAS --" (no
// fresh feed). Call with the LVGL lock held.
void ui_rack_set_nas(float cpu_c, float nvme_c, bool valid);

#ifdef __cplusplus
}
#endif
