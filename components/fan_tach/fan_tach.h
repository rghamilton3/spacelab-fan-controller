#pragma once

#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Standard PC 4-pin fan tachometer: two low pulses per revolution.
#define FAN_TACH_PULSES_PER_REV_DEFAULT 2

typedef struct fan_tach_dev_t *fan_tach_handle_t;

typedef struct {
    int      gpio;            // GPIO wired to the fan/hub TACH (sense) line.
    uint32_t pulses_per_rev;  // Tach pulses per revolution (2 for typical PC fans).
    bool     internal_pullup; // Enable the ~45 kOhm internal pull-up. The tach is
                              // open-collector; for long rack runs prefer an
                              // external 10 kOhm pull-up to 3.3 V and set false.
    uint32_t glitch_ns;       // PCNT glitch-filter width; pulses shorter than this
                              // are rejected as noise. 0 disables. 1000 is sane.
} fan_tach_config_t;

// Claims a PCNT unit + channel counting rising edges on cfg->gpio. On success
// *out receives a handle for fan_tach_read_rpm(). The counter free-runs after
// this returns; no task is started.
esp_err_t fan_tach_init(const fan_tach_config_t *cfg, fan_tach_handle_t *out);

// Computes RPM from the pulses accumulated since the previous call, divided by
// the wall-clock time elapsed since then (so the caller sets the sample window
// by how often it calls). The counter is cleared on each call.
//
// The first call after init only primes the timer and returns *rpm = 0; call it
// again after your sample interval for the first real reading. Returns
// ESP_ERR_INVALID_STATE if not enough time has elapsed to measure.
esp_err_t fan_tach_read_rpm(fan_tach_handle_t dev, float *rpm);

#ifdef __cplusplus
}
#endif
