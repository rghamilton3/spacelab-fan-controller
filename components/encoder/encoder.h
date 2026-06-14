#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// A detented rotary encoder emits one full quadrature cycle — four PCNT counts
// with the decode below — per mechanical detent. The driver divides by this so
// callers see whole detents ("clicks") rather than raw quadrature counts.
#define ENCODER_COUNTS_PER_DETENT_DEFAULT 4

typedef struct encoder_dev_t *encoder_handle_t;

typedef struct {
    int      gpio_a;            // Quadrature phase A.
    int      gpio_b;            // Quadrature phase B. Swap A/B to flip direction.
    int      gpio_button;       // Push switch (active-low). Pass -1 for none.
    int      counts_per_detent; // 0 -> ENCODER_COUNTS_PER_DETENT_DEFAULT.
    uint32_t glitch_ns;         // PCNT glitch-filter width; 0 disables. 1000 is sane.
} encoder_config_t;

// Claims a PCNT unit + two channels decoding the quadrature signal on
// cfg->gpio_a / cfg->gpio_b (4x decode), and, if cfg->gpio_button >= 0,
// configures that pin as a pulled-up input for the push switch. Internal
// pull-ups are enabled on all three lines (mechanical encoders are open
// contacts). The counter free-runs after this returns; no task is started.
esp_err_t encoder_init(const encoder_config_t *cfg, encoder_handle_t *out);

// Signed number of detents turned since the previous call (clockwise positive
// with the default wiring). Sub-detent motion is carried over internally so a
// slow turn never drops a click. *delta is 0 when the knob hasn't moved.
esp_err_t encoder_read_delta(encoder_handle_t dev, int *delta);

// Debounced push-switch state (true = pressed). Poll this regularly — debounce
// is sampled per call. *pressed is always false when no button is configured.
esp_err_t encoder_button_pressed(encoder_handle_t dev, bool *pressed);

#ifdef __cplusplus
}
#endif
