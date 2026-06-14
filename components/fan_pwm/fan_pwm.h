#pragma once

#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Noctua / ARCTIC-hub PWM target. Noctua specifies 21-28 kHz; 25 kHz is mid-band
// and safely above audible.
#define FAN_PWM_FREQ_HZ_DEFAULT 25000

// Brings up a single LEDC PWM channel on `gpio` at `freq_hz` (pass 0 for the
// 25 kHz default). One channel drives the whole ARCTIC hub — all fans share this
// duty cycle. Starts at 0% (fans stopped). There is only one PWM domain, so this
// is a module singleton, not a handle.
esp_err_t fan_pwm_init(int gpio, uint32_t freq_hz);

// Sets fan speed as a percentage, clamped to [0, 100]. 0 = stopped (Noctua fans
// halt at 0% duty), 100 = full speed. Takes effect immediately.
esp_err_t fan_pwm_set_percent(float percent);

// Returns the last commanded percentage (0 if not yet initialised).
float fan_pwm_get_percent(void);

#ifdef __cplusplus
}
#endif
