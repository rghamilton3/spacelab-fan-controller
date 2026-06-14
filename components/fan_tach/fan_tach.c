// Fan tachometer reader via the ESP32-S3 PCNT (pulse counter) peripheral.
//
// A 4-pin PC fan's TACH line is an open-collector output that pulses low twice
// per revolution. We count rising edges in hardware (no CPU per pulse) and turn
// pulses-per-second into RPM. The ARCTIC Case Fan Hub forwards only fan slot 1's
// tach to its host connector, so a single channel covers the whole hub.
//
// Wiring: TACH -> cfg->gpio, and the ESP32 ground MUST be tied to the hub's
// SATA/PSU ground or the open-collector signal has no return path. Pull the line
// up to 3.3 V only (internal pull-up here, or an external 10 kOhm) — never 12 V.

#include "fan_tach.h"

#include <stdlib.h>

#include "driver/pulse_cnt.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_check.h"
#include "esp_log.h"

static const char *TAG = "fan_tach";

// The S3 counter is 16-bit signed. We clear on every read and only ever count
// up, so the limits just need to comfortably exceed one sample window's pulses
// (a 3000 RPM fan is ~100 Hz — a few hundred counts per second at most).
#define FAN_TACH_HIGH_LIMIT 30000
#define FAN_TACH_LOW_LIMIT  (-1)

// Need a measurable window before pulses/sec means anything.
#define FAN_TACH_MIN_WINDOW_US 50000  // 50 ms

struct fan_tach_dev_t {
    pcnt_unit_handle_t    unit;
    pcnt_channel_handle_t chan;
    uint32_t              pulses_per_rev;
    int64_t               last_us;   // esp_timer time of the previous read; <0 = unprimed.
};

esp_err_t fan_tach_init(const fan_tach_config_t *cfg, fan_tach_handle_t *out)
{
    ESP_RETURN_ON_FALSE(cfg != NULL && out != NULL, ESP_ERR_INVALID_ARG, TAG, "bad args");
    ESP_RETURN_ON_FALSE(cfg->gpio >= 0, ESP_ERR_INVALID_ARG, TAG, "bad gpio");
    ESP_RETURN_ON_FALSE(cfg->pulses_per_rev > 0, ESP_ERR_INVALID_ARG, TAG, "pulses_per_rev must be > 0");

    fan_tach_handle_t dev = calloc(1, sizeof(*dev));
    ESP_RETURN_ON_FALSE(dev != NULL, ESP_ERR_NO_MEM, TAG, "no mem");
    dev->pulses_per_rev = cfg->pulses_per_rev;
    dev->last_us = -1;

    esp_err_t ret = ESP_OK;  // ESP_GOTO_ON_ERROR sets this on the failure paths.

    const pcnt_unit_config_t unit_cfg = {
        .high_limit = FAN_TACH_HIGH_LIMIT,
        .low_limit = FAN_TACH_LOW_LIMIT,
    };
    ESP_GOTO_ON_ERROR(pcnt_new_unit(&unit_cfg, &dev->unit), fail_mem, TAG, "new unit");

    if (cfg->glitch_ns > 0) {
        const pcnt_glitch_filter_config_t filter_cfg = { .max_glitch_ns = cfg->glitch_ns };
        ESP_GOTO_ON_ERROR(pcnt_unit_set_glitch_filter(dev->unit, &filter_cfg),
                          fail_unit, TAG, "glitch filter");
    }

    const pcnt_chan_config_t chan_cfg = {
        .edge_gpio_num = cfg->gpio,
        .level_gpio_num = -1,  // No direction control; we only ever count up.
    };
    ESP_GOTO_ON_ERROR(pcnt_new_channel(dev->unit, &chan_cfg, &dev->chan),
                      fail_unit, TAG, "new channel");

    // Count one edge per tach pulse; ignore the falling edge.
    ESP_GOTO_ON_ERROR(pcnt_channel_set_edge_action(dev->chan,
                          PCNT_CHANNEL_EDGE_ACTION_INCREASE,
                          PCNT_CHANNEL_EDGE_ACTION_HOLD),
                      fail_chan, TAG, "edge action");

    // The PCNT driver leaves the GPIO without a pull; the open-collector tach
    // needs one to idle high. Apply after channel creation so it isn't reset.
    if (cfg->internal_pullup) {
        ESP_GOTO_ON_ERROR(gpio_set_pull_mode(cfg->gpio, GPIO_PULLUP_ONLY),
                          fail_chan, TAG, "pull-up");
    }

    ESP_GOTO_ON_ERROR(pcnt_unit_enable(dev->unit), fail_chan, TAG, "enable");
    ESP_GOTO_ON_ERROR(pcnt_unit_clear_count(dev->unit), fail_enabled, TAG, "clear");
    ESP_GOTO_ON_ERROR(pcnt_unit_start(dev->unit), fail_enabled, TAG, "start");

    ESP_LOGI(TAG, "tach on GPIO%d, %lu pulses/rev, pull-up %s, glitch %lu ns",
             cfg->gpio, (unsigned long)cfg->pulses_per_rev,
             cfg->internal_pullup ? "on" : "off", (unsigned long)cfg->glitch_ns);
    *out = dev;
    return ESP_OK;

fail_enabled:
    pcnt_unit_disable(dev->unit);
fail_chan:
    pcnt_del_channel(dev->chan);
fail_unit:
    pcnt_del_unit(dev->unit);
fail_mem:
    free(dev);
    return ret;
}

esp_err_t fan_tach_read_rpm(fan_tach_handle_t dev, float *rpm)
{
    ESP_RETURN_ON_FALSE(dev != NULL && rpm != NULL, ESP_ERR_INVALID_ARG, TAG, "bad args");

    int count = 0;
    ESP_RETURN_ON_ERROR(pcnt_unit_get_count(dev->unit, &count), TAG, "get count");
    ESP_RETURN_ON_ERROR(pcnt_unit_clear_count(dev->unit), TAG, "clear count");

    const int64_t now = esp_timer_get_time();
    const int64_t prev = dev->last_us;
    dev->last_us = now;

    // First call just starts the clock; there's no window to measure against yet.
    if (prev < 0) {
        *rpm = 0.0f;
        return ESP_OK;
    }

    const int64_t elapsed_us = now - prev;
    if (elapsed_us < FAN_TACH_MIN_WINDOW_US) {
        *rpm = 0.0f;
        return ESP_ERR_INVALID_STATE;
    }

    // pulses/sec -> rev/sec -> rev/min
    const float pulses_per_sec = (float)count * 1e6f / (float)elapsed_us;
    *rpm = pulses_per_sec * 60.0f / (float)dev->pulses_per_rev;
    return ESP_OK;
}
