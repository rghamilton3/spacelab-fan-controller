// Rotary encoder reader via the ESP32-S3 PCNT (pulse counter) peripheral.
//
// A quadrature encoder drives two phases 90 deg out of step; their relative
// order encodes direction. We let PCNT decode it in hardware (no CPU per edge)
// using the standard two-channel scheme: each channel counts edges of one phase
// and uses the other phase as the level/direction signal, so one detent of an
// ordinary encoder yields four counts. encoder_read_delta() converts those
// counts to whole detents, carrying any remainder so slow turns lose no clicks.
//
// This is a sibling of fan_tach (also PCNT) — the S3 has four PCNT units, so the
// two coexist on separate units. The push switch is read by plain GPIO with a
// short software debounce.
//
// Wiring: phase A/B -> cfg->gpio_a/gpio_b, switch -> cfg->gpio_button to GND.
// All three get internal pull-ups; an encoder's contacts are open otherwise.

#include "encoder.h"

#include <stdlib.h>

#include "driver/pulse_cnt.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_check.h"
#include "esp_log.h"

static const char *TAG = "encoder";

// Generous symmetric limits: the count is cleared on every read and a human
// can't out-spin a poll loop, so these never actually clamp in practice.
#define ENCODER_HIGH_LIMIT  30000
#define ENCODER_LOW_LIMIT   (-30000)

// A switch is "settled" once its raw level holds for this long. 15 ms swallows
// contact bounce while staying well under a deliberate press.
#define ENCODER_DEBOUNCE_US 15000

struct encoder_dev_t {
    pcnt_unit_handle_t    unit;
    pcnt_channel_handle_t chan_a;
    pcnt_channel_handle_t chan_b;
    int                   counts_per_detent;
    int                   remainder;       // sub-detent counts carried to next read

    int      button_gpio;                  // -1 when no switch is configured
    bool     btn_stable;                   // debounced state (true = pressed)
    bool     btn_last_raw;                 // most recent raw sample
    int64_t  btn_changed_us;               // when btn_last_raw last flipped
};

esp_err_t encoder_init(const encoder_config_t *cfg, encoder_handle_t *out)
{
    ESP_RETURN_ON_FALSE(cfg != NULL && out != NULL, ESP_ERR_INVALID_ARG, TAG, "bad args");
    ESP_RETURN_ON_FALSE(cfg->gpio_a >= 0 && cfg->gpio_b >= 0, ESP_ERR_INVALID_ARG,
                        TAG, "bad gpio");

    encoder_handle_t dev = calloc(1, sizeof(*dev));
    ESP_RETURN_ON_FALSE(dev != NULL, ESP_ERR_NO_MEM, TAG, "no mem");
    dev->counts_per_detent = cfg->counts_per_detent > 0 ? cfg->counts_per_detent
                                                        : ENCODER_COUNTS_PER_DETENT_DEFAULT;
    dev->button_gpio = cfg->gpio_button;

    esp_err_t ret = ESP_OK;  // ESP_GOTO_ON_ERROR sets this on the failure paths.

    const pcnt_unit_config_t unit_cfg = {
        .high_limit = ENCODER_HIGH_LIMIT,
        .low_limit = ENCODER_LOW_LIMIT,
    };
    ESP_GOTO_ON_ERROR(pcnt_new_unit(&unit_cfg, &dev->unit), fail_mem, TAG, "new unit");

    if (cfg->glitch_ns > 0) {
        const pcnt_glitch_filter_config_t filter_cfg = { .max_glitch_ns = cfg->glitch_ns };
        ESP_GOTO_ON_ERROR(pcnt_unit_set_glitch_filter(dev->unit, &filter_cfg),
                          fail_unit, TAG, "glitch filter");
    }

    // Channel A counts phase-A edges, steered by phase B; channel B is the mirror
    // image. The opposite edge/level actions on the two channels are what make a
    // forward step net +4 and a backward step net -4 (full 4x quadrature decode).
    const pcnt_chan_config_t chan_a_cfg = {
        .edge_gpio_num = cfg->gpio_a,
        .level_gpio_num = cfg->gpio_b,
    };
    ESP_GOTO_ON_ERROR(pcnt_new_channel(dev->unit, &chan_a_cfg, &dev->chan_a),
                      fail_unit, TAG, "new channel A");

    const pcnt_chan_config_t chan_b_cfg = {
        .edge_gpio_num = cfg->gpio_b,
        .level_gpio_num = cfg->gpio_a,
    };
    ESP_GOTO_ON_ERROR(pcnt_new_channel(dev->unit, &chan_b_cfg, &dev->chan_b),
                      fail_chan_a, TAG, "new channel B");

    ESP_GOTO_ON_ERROR(pcnt_channel_set_edge_action(dev->chan_a,
                          PCNT_CHANNEL_EDGE_ACTION_DECREASE,
                          PCNT_CHANNEL_EDGE_ACTION_INCREASE),
                      fail_chan_b, TAG, "A edge action");
    ESP_GOTO_ON_ERROR(pcnt_channel_set_level_action(dev->chan_a,
                          PCNT_CHANNEL_LEVEL_ACTION_KEEP,
                          PCNT_CHANNEL_LEVEL_ACTION_INVERSE),
                      fail_chan_b, TAG, "A level action");
    ESP_GOTO_ON_ERROR(pcnt_channel_set_edge_action(dev->chan_b,
                          PCNT_CHANNEL_EDGE_ACTION_INCREASE,
                          PCNT_CHANNEL_EDGE_ACTION_DECREASE),
                      fail_chan_b, TAG, "B edge action");
    ESP_GOTO_ON_ERROR(pcnt_channel_set_level_action(dev->chan_b,
                          PCNT_CHANNEL_LEVEL_ACTION_KEEP,
                          PCNT_CHANNEL_LEVEL_ACTION_INVERSE),
                      fail_chan_b, TAG, "B level action");

    // PCNT leaves the phase GPIOs without a pull; the encoder's contacts are open
    // so both need to idle high. Apply after channel creation so it isn't reset.
    ESP_GOTO_ON_ERROR(gpio_set_pull_mode(cfg->gpio_a, GPIO_PULLUP_ONLY),
                      fail_chan_b, TAG, "pull-up A");
    ESP_GOTO_ON_ERROR(gpio_set_pull_mode(cfg->gpio_b, GPIO_PULLUP_ONLY),
                      fail_chan_b, TAG, "pull-up B");

    ESP_GOTO_ON_ERROR(pcnt_unit_enable(dev->unit), fail_chan_b, TAG, "enable");
    ESP_GOTO_ON_ERROR(pcnt_unit_clear_count(dev->unit), fail_enabled, TAG, "clear");
    ESP_GOTO_ON_ERROR(pcnt_unit_start(dev->unit), fail_enabled, TAG, "start");

    if (dev->button_gpio >= 0) {
        const gpio_config_t btn_cfg = {
            .pin_bit_mask = 1ULL << dev->button_gpio,
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_ENABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        ESP_GOTO_ON_ERROR(gpio_config(&btn_cfg), fail_started, TAG, "button config");
    }

    ESP_LOGI(TAG, "encoder on A=%d B=%d, %d counts/detent, button=%d, glitch %lu ns",
             cfg->gpio_a, cfg->gpio_b, dev->counts_per_detent, dev->button_gpio,
             (unsigned long)cfg->glitch_ns);
    *out = dev;
    return ESP_OK;

fail_started:
    pcnt_unit_stop(dev->unit);
fail_enabled:
    pcnt_unit_disable(dev->unit);
fail_chan_b:
    pcnt_del_channel(dev->chan_b);
fail_chan_a:
    pcnt_del_channel(dev->chan_a);
fail_unit:
    pcnt_del_unit(dev->unit);
fail_mem:
    free(dev);
    return ret;
}

esp_err_t encoder_read_delta(encoder_handle_t dev, int *delta)
{
    ESP_RETURN_ON_FALSE(dev != NULL && delta != NULL, ESP_ERR_INVALID_ARG, TAG, "bad args");

    int count = 0;
    ESP_RETURN_ON_ERROR(pcnt_unit_get_count(dev->unit, &count), TAG, "get count");
    ESP_RETURN_ON_ERROR(pcnt_unit_clear_count(dev->unit), TAG, "clear count");

    // Fold in whatever didn't make a full detent last time. Integer division
    // truncates toward zero, so the remainder keeps the sign of the leftover
    // motion and a reversal can't strand a half-click.
    const int total = count + dev->remainder;
    const int detents = total / dev->counts_per_detent;
    dev->remainder = total - detents * dev->counts_per_detent;

    *delta = detents;
    return ESP_OK;
}

esp_err_t encoder_button_pressed(encoder_handle_t dev, bool *pressed)
{
    ESP_RETURN_ON_FALSE(dev != NULL && pressed != NULL, ESP_ERR_INVALID_ARG, TAG, "bad args");

    if (dev->button_gpio < 0) {
        *pressed = false;
        return ESP_OK;
    }

    const bool raw = (gpio_get_level(dev->button_gpio) == 0);  // active-low
    const int64_t now = esp_timer_get_time();

    if (raw != dev->btn_last_raw) {
        dev->btn_last_raw = raw;
        dev->btn_changed_us = now;
    } else if (now - dev->btn_changed_us >= ENCODER_DEBOUNCE_US) {
        dev->btn_stable = raw;  // held steady long enough to trust
    }

    *pressed = dev->btn_stable;
    return ESP_OK;
}
