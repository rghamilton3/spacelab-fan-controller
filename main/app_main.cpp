// SpaceLab Fan Controller — application entry point.
//
// Scaffolded from the LilyGO T-Encoder-Pro reference, ported to ESP-IDF v6.x.
// Brings up NVS, the AMOLED + LVGL, and the shared I2C bus, then runs the rack
// temperature UI fed by a TMP117. Fan control hangs off the TODOs below.

#include <cstdio>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_chip_info.h"
#include "esp_psram.h"
#include "esp_system.h"
#include "esp_log.h"
#include "nvs_flash.h"

#include "pin_config.h"
#include "display.h"
#include "lvgl_port.h"
#include "i2c_bus.h"
#include "tmp117.h"
#include "fan_tach.h"
#include "fan_pwm.h"
#include "ui.h"

namespace {
constexpr char kTag[] = "fan-ctrl";

// How often we sample the rack temperature and refresh the UI.
constexpr TickType_t kTempPeriod = pdMS_TO_TICKS(1000);

// Tach sample window. Longer windows average out jitter and give finer
// resolution at low RPM (fewer pulses to count); 1 s is a good default.
constexpr TickType_t kTachPeriod = pdMS_TO_TICKS(1000);

// Fixed fan duty until the encoder / temperature curve drives it. All fans on
// the hub share this single duty cycle (ganged). Set to full speed for now so
// the tach reading can be checked against the fan's rated max.
constexpr float kFanDutyPercent = 100.0f;

tmp117_handle_t s_tmp117 = nullptr;
fan_tach_handle_t s_fan_tach = nullptr;

// Polls the TMP117 and pushes each reading into the UI (under the LVGL lock,
// since this runs off the LVGL task). A failed read shows the placeholder
// rather than a stale value.
void temp_task(void *) {
    while (true) {
        float celsius = 0.0f;
        esp_err_t err = tmp117_read_celsius(s_tmp117, &celsius);
        const bool ok = (err == ESP_OK);
        if (ok) {
            ESP_LOGI(kTag, "rack temp: %.2f C", celsius);
        } else {
            ESP_LOGW(kTag, "TMP117 read failed: %s", esp_err_to_name(err));
        }

        if (lvgl_port_lock(0)) {
            ui_rack_set_temp(celsius, ok);
            lvgl_port_unlock();
        }

        vTaskDelay(kTempPeriod);
    }
}

// Median of up to kTachFilterLen recent samples. The internal pull-up gives
// slow tach edges that PCNT occasionally double-counts; those spurious counts
// only ever inflate RPM, showing up as one-off upward spikes. A median rejects
// them where a mean would be dragged up. Returns the median of the first
// `count` entries (a copy is sorted so the ring buffer keeps insertion order).
constexpr int kTachFilterLen = 5;

float tach_median(const float *samples, int count) {
    float sorted[kTachFilterLen];
    for (int i = 0; i < count; i++) sorted[i] = samples[i];
    for (int i = 1; i < count; i++) {  // insertion sort — tiny, fixed window
        float v = sorted[i];
        int j = i - 1;
        while (j >= 0 && sorted[j] > v) { sorted[j + 1] = sorted[j]; j--; }
        sorted[j + 1] = v;
    }
    return sorted[count / 2];
}

// Samples the fan-hub tach once per kTachPeriod and logs both the raw reading
// and a median-filtered RPM. The first reading after init only primes the timer
// (returns 0); ESP_ERR_INVALID_STATE means the window was too short to measure
// and is skipped silently.
void tach_task(void *) {
    float window[kTachFilterLen] = {};
    int filled = 0;   // valid entries so far (caps at kTachFilterLen)
    int next = 0;     // ring-buffer write index

    while (true) {
        vTaskDelay(kTachPeriod);

        float rpm = 0.0f;
        esp_err_t err = fan_tach_read_rpm(s_fan_tach, &rpm);
        if (err == ESP_ERR_INVALID_STATE) {
            continue;  // window too short — skip silently
        }
        if (err != ESP_OK) {
            ESP_LOGW(kTag, "tach read failed: %s", esp_err_to_name(err));
            continue;
        }

        window[next] = rpm;
        next = (next + 1) % kTachFilterLen;
        if (filled < kTachFilterLen) filled++;

        float filtered = tach_median(window, filled);
        ESP_LOGI(kTag, "fan RPM: %.0f (raw %.0f)", filtered, rpm);

        if (lvgl_port_lock(0)) {
            ui_rack_set_rpm(filtered, true);
            lvgl_port_unlock();
        }
    }
}

void log_board_info() {
    esp_chip_info_t chip{};
    esp_chip_info(&chip);
    ESP_LOGI(kTag, "ESP32-S3 rev %d, %d core(s)", chip.revision, chip.cores);

    if (esp_psram_is_initialized()) {
        ESP_LOGI(kTag, "PSRAM: %u KB", static_cast<unsigned>(esp_psram_get_size() / 1024));
    } else {
        ESP_LOGW(kTag, "PSRAM not initialised");
    }

    ESP_LOGI(kTag, "Pin map — knob A/B/key=%d/%d/%d, buzzer=%d, touch I2C=%d/%d, sensor I2C=%d/%d",
             KNOB_DATA_A, KNOB_DATA_B, KNOB_KEY, BUZZER_DATA,
             IIC_SDA, IIC_SCL, SENSOR_IIC_SDA, SENSOR_IIC_SCL);
}
}  // namespace

extern "C" void app_main(void) {
    // NVS is required by Wi-Fi/BT and is a good place to persist fan settings.
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    } else {
        ESP_ERROR_CHECK(err);
    }

    log_board_info();

    // Bring up the SH8601 AMOLED, then attach LVGL.
    ESP_ERROR_CHECK(display_init());
    ESP_ERROR_CHECK(lvgl_port_init(display_panel(), display_io()));

    // Shared I2C bus + the rack temperature sensor. A missing/failed sensor is
    // not fatal — the UI just shows its placeholder until one appears.
    ESP_ERROR_CHECK(i2c_bus_init());
    esp_err_t terr = tmp117_init(i2c_bus_handle(), TMP117_I2C_ADDR_DEFAULT, &s_tmp117);
    if (terr != ESP_OK) {
        ESP_LOGE(kTag, "TMP117 init failed: %s — UI will show placeholder",
                 esp_err_to_name(terr));
    }

    // Build the rack temperature screen (LVGL calls need the lock held).
    if (lvgl_port_lock(0)) {
        ui_rack_init();
        lvgl_port_unlock();
    }

    if (s_tmp117 != nullptr) {
        xTaskCreate(temp_task, "temp", 4096, nullptr, 4, nullptr);
    }

    // Fan-hub tach (RPM sense). A failed init is not fatal — we just won't have
    // an RPM reading. See pin_config.h for the wiring/grounding requirements.
    const fan_tach_config_t tach_cfg = {
        .gpio = FAN_TACH,
        .pulses_per_rev = FAN_TACH_PULSES_PER_REV_DEFAULT,
        .internal_pullup = true,  // Sealed device — no spare 3.3 V for an external pull-up.
        .glitch_ns = 1000,
    };
    esp_err_t ferr = fan_tach_init(&tach_cfg, &s_fan_tach);
    if (ferr == ESP_OK) {
        xTaskCreate(tach_task, "tach", 3072, nullptr, 4, nullptr);
    } else {
        ESP_LOGE(kTag, "fan tach init failed: %s — no RPM readings", esp_err_to_name(ferr));
    }

    // Fan PWM (ganged — one duty drives the whole hub). Driving the line to a
    // defined level also stops the fans wandering as they do when it floats.
    esp_err_t perr = fan_pwm_init(FAN_PWM, FAN_PWM_FREQ_HZ_DEFAULT);
    if (perr == ESP_OK) {
        ESP_ERROR_CHECK(fan_pwm_set_percent(kFanDutyPercent));
        ESP_LOGI(kTag, "fan PWM set to %.0f%%", kFanDutyPercent);
    } else {
        ESP_LOGE(kTag, "fan PWM init failed: %s — fans uncontrolled", esp_err_to_name(perr));
    }

    // TODO: bring up the rotary encoder (PCNT on KNOB_DATA_A/B + button on KNOB_KEY).
    // TODO: drive fan duty from the encoder and/or a temperature curve.

    ESP_LOGI(kTag, "SpaceLab fan controller booted.");
}
