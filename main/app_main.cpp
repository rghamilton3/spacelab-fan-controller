// SpaceLab Fan Controller — application entry point.
//
// Scaffolded from the LilyGO T-Encoder-Pro reference, ported to ESP-IDF v6.x.
// Brings up NVS, the AMOLED + LVGL, the shared I2C bus and the fan hub, then
// runs the fans automatically from three inputs: the rack TMP117, and the NAS
// CPU and NVMe temperatures pushed over Wi-Fi (see components/net_api). The
// knob is a timed manual override on top of that. Curves and safety thresholds
// live in components/fan_curve.

#include <atomic>
#include <cmath>
#include <cstdio>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "esp_chip_info.h"
#include "esp_psram.h"
#include "esp_system.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs_flash.h"

#include "pin_config.h"
#include "display.h"
#include "lvgl_port.h"
#include "i2c_bus.h"
#include "tmp117.h"
#include "fan_tach.h"
#include "fan_pwm.h"
#include "fan_curve.h"
#include "encoder.h"
#include "nas_input.h"
#include "net_api.h"
#include "telemetry.h"
#include "ui.h"

namespace {
constexpr char kTag[] = "fan-ctrl";

// How often we sample the rack temperature and refresh the UI.
constexpr TickType_t kTempPeriod = pdMS_TO_TICKS(1000);

// Tach sample window. Longer windows average out jitter and give finer
// resolution at low RPM (fewer pulses to count); 1 s is a good default.
constexpr TickType_t kTachPeriod = pdMS_TO_TICKS(1000);

// Knob feel and override behaviour. Turning the knob, or pressing it for quiet,
// holds that duty for kOverrideUs and then hands back to the automatic curve.
// A press while overridden returns to automatic immediately.
constexpr float kFanDutyStep = 5.0f;                       // duty change per detent
constexpr TickType_t kEncoderPeriod = pdMS_TO_TICKS(20);   // knob poll + debounce
constexpr int64_t kOverrideUs = 30LL * 60 * 1000 * 1000;   // 30 min

// Control loop cadence, and how fast automatic duty may move. Up fast so a hot
// NAS is answered within seconds; down slowly so the fans coast instead of
// hunting on every short CPU burst (100% -> 20% takes ~2.5 min).
constexpr TickType_t kControlPeriod = pdMS_TO_TICKS(100);
constexpr int kControlPublishEvery = 10;   // publish UI/telemetry once per second
constexpr float kSlewUpPerS = 5.0f;
constexpr float kSlewDownPerS = 0.5f;

// How often the rack telemetry line is streamed to the HUD over USB.
constexpr uint32_t kTelemetryPeriodMs = 1000;

tmp117_handle_t s_tmp117 = nullptr;
fan_tach_handle_t s_fan_tach = nullptr;
encoder_handle_t s_encoder = nullptr;

// Latest rack reading, written by temp_task, read by control_task.
std::atomic<float> s_rack_c{0.0f};
std::atomic<bool> s_rack_ok{false};

// Knob input, posted by encoder_task and consumed by control_task, so the
// control loop is the only owner of the fan duty.
struct KnobEvent {
    int delta;      // detents turned (signed); 0 for a press
    bool press;
};
QueueHandle_t s_knob_q = nullptr;

// Polls the TMP117 and pushes each reading into the UI (under the LVGL lock,
// since this runs off the LVGL task). A failed read shows the placeholder
// rather than a stale value, and makes the control loop fail safe.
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
        s_rack_c.store(celsius);
        s_rack_ok.store(ok);

        if (lvgl_port_lock(0)) {
            ui_rack_set_temp(celsius, ok);
            lvgl_port_unlock();
        }
        telemetry_set_temp(celsius, ok);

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
        telemetry_set_rpm(filtered, true);
    }
}

// Polls the encoder and forwards detents and button presses (press edge only)
// to the control loop.
void encoder_task(void *) {
    bool btn_prev = false;
    while (true) {
        vTaskDelay(kEncoderPeriod);

        int delta = 0;
        if (encoder_read_delta(s_encoder, &delta) == ESP_OK && delta != 0) {
            KnobEvent ev{delta, false};
            xQueueSend(s_knob_q, &ev, 0);
        }

        bool btn = false;
        encoder_button_pressed(s_encoder, &btn);
        if (btn && !btn_prev) {
            KnobEvent ev{0, true};
            xQueueSend(s_knob_q, &ev, 0);
        }
        btn_prev = btn;
    }
}

enum class Mode { Auto, Manual, Quiet };

const char *mode_name(Mode m) {
    switch (m) {
    case Mode::Auto:   return "auto";
    case Mode::Manual: return "manual";
    case Mode::Quiet:  return "quiet";
    }
    return "?";
}

const char *src_label(fan_src_t src) {
    switch (src) {
    case FAN_SRC_RACK:     return "AUTO - RACK";
    case FAN_SRC_NAS_CPU:  return "AUTO - NAS CPU";
    case FAN_SRC_NAS_NVME: return "AUTO - NAS NVMe";
    case FAN_SRC_FAILSAFE: return "AUTO - FAILSAFE";
    }
    return "AUTO";
}

float clamp_duty(float d) {
    return d < 0.0f ? 0.0f : (d > 100.0f ? 100.0f : d);
}

// Owns the fan duty. Each tick: apply knob events, evaluate the automatic
// target from the rack and NAS inputs, expire or cancel any manual override,
// and drive the PWM. Publishes to the UI and telemetry once per second.
void control_task(void *) {
    fan_slew_t slew;
    fan_slew_init(&slew, FAN_FAILSAFE_DUTY, kSlewUpPerS, kSlewDownPerS);

    Mode mode = Mode::Auto;
    float override_duty = 0.0f;
    int64_t override_until = 0;
    float applied = FAN_FAILSAFE_DUTY;  // what app_main set at boot
    fan_src_t last_src = FAN_SRC_FAILSAFE;
    int tick = 0;
    const float dt_s = static_cast<float>(pdTICKS_TO_MS(kControlPeriod)) / 1000.0f;

    while (true) {
        vTaskDelay(kControlPeriod);
        const int64_t now = esp_timer_get_time();

        // Knob events.
        KnobEvent ev;
        while (xQueueReceive(s_knob_q, &ev, 0) == pdTRUE) {
            if (ev.press) {
                if (mode == Mode::Auto) {
                    mode = Mode::Quiet;
                    override_duty = 0.0f;
                    override_until = now + kOverrideUs;
                } else {
                    mode = Mode::Auto;
                }
            } else {
                if (mode == Mode::Auto) {
                    override_duty = applied;  // turn from where the fans are now
                }
                mode = Mode::Manual;
                override_duty = clamp_duty(override_duty + ev.delta * kFanDutyStep);
                override_until = now + kOverrideUs;
            }
            ESP_LOGI(kTag, "knob -> %s%s", mode_name(mode),
                     mode == Mode::Auto ? "" : " (30 min)");
        }

        // Inputs and automatic target.
        fan_inputs_t in = {};
        in.rack_ok = s_rack_ok.load();
        in.rack_c = s_rack_c.load();
        in.nas_seen = nas_input_get(&in.nas_cpu_c, &in.nas_nvme_c, &in.nas_age_s);
        fan_src_t src = FAN_SRC_RACK;
        const float target = fan_auto_target(&in, &src);

        // Overrides end on timeout, or early if the NAS is near its limits.
        if (mode != Mode::Auto) {
            if (now >= override_until) {
                ESP_LOGI(kTag, "override expired -> auto");
                mode = Mode::Auto;
            } else if (fan_nas_critical(&in)) {
                ESP_LOGW(kTag, "NAS critical (CPU %.1f C, NVMe %.1f C) -> auto",
                         in.nas_cpu_c, in.nas_nvme_c);
                mode = Mode::Auto;
            }
        }

        float duty;
        if (mode == Mode::Auto) {
            duty = fan_slew_step(&slew, target, dt_s);
        } else {
            duty = override_duty;
            fan_slew_reset(&slew, duty);  // back in auto, ramp from here
        }

        if (std::fabs(duty - applied) >= 0.25f) {
            esp_err_t err = fan_pwm_set_percent(duty);
            if (err != ESP_OK) {
                ESP_LOGW(kTag, "fan PWM set failed: %s", esp_err_to_name(err));
            } else {
                applied = duty;
            }
        }

        if (src != last_src) {
            ESP_LOGI(kTag, "auto source %s -> %s (target %.0f%%)",
                     fan_src_name(last_src), fan_src_name(src), target);
            last_src = src;
        }

        if (++tick % kControlPublishEvery != 0) {
            continue;
        }

        const bool nas_fresh = fan_nas_fresh(&in);
        const uint32_t left_s = (mode == Mode::Auto)
            ? 0 : static_cast<uint32_t>((override_until - now) / 1000000);

        telemetry_set_duty(applied, mode == Mode::Quiet);
        telemetry_set_control(mode_name(mode), fan_src_name(src), target, left_s);
        telemetry_set_nas(nas_fresh, in.nas_cpu_c, in.nas_nvme_c,
                          in.nas_seen ? in.nas_age_s : -1.0f);

        char mode_text[24];
        if (mode == Mode::Auto) {
            snprintf(mode_text, sizeof(mode_text), "%s", src_label(src));
        } else {
            snprintf(mode_text, sizeof(mode_text), "%s %lum",
                     mode == Mode::Quiet ? "QUIET" : "MANUAL",
                     static_cast<unsigned long>((left_s + 59) / 60));
        }
        if (lvgl_port_lock(0)) {
            ui_rack_set_duty(applied);
            ui_rack_set_mode(mode_text, mode != Mode::Auto);
            ui_rack_set_nas(in.nas_cpu_c, in.nas_nvme_c, nas_fresh);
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
    // NVS backs the Wi-Fi driver's calibration and credentials cache.
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    } else {
        ESP_ERROR_CHECK(err);
    }

    log_board_info();

    // Fans first: drive the PWM line to the failsafe duty before anything
    // slower (display, Wi-Fi) can stall boot, so the rack is never uncontrolled.
    // Driving the line to a defined level also stops the fans wandering as they
    // do when it floats.
    bool pwm_ok = false;
    esp_err_t perr = fan_pwm_init(FAN_PWM, FAN_PWM_FREQ_HZ_DEFAULT);
    if (perr == ESP_OK) {
        pwm_ok = true;
        ESP_ERROR_CHECK(fan_pwm_set_percent(FAN_FAILSAFE_DUTY));
        ESP_LOGI(kTag, "fan PWM set to %.0f%% until the first readings arrive",
                 FAN_FAILSAFE_DUTY);
        telemetry_set_duty(FAN_FAILSAFE_DUTY, false);
    } else {
        ESP_LOGE(kTag, "fan PWM init failed: %s — fans uncontrolled", esp_err_to_name(perr));
    }

    // Bring up the SH8601 AMOLED, then attach LVGL.
    ESP_ERROR_CHECK(display_init());
    ESP_ERROR_CHECK(lvgl_port_init(display_panel(), display_io()));

    // Shared I2C bus + the rack temperature sensor. A missing/failed sensor is
    // not fatal — the UI shows its placeholder and the control loop fails safe.
    ESP_ERROR_CHECK(i2c_bus_init());
    esp_err_t terr = tmp117_init(i2c_bus_handle(), TMP117_I2C_ADDR_DEFAULT, &s_tmp117);
    if (terr != ESP_OK) {
        ESP_LOGE(kTag, "TMP117 init failed: %s — UI will show placeholder",
                 esp_err_to_name(terr));
    }

    // Build the dashboard (LVGL calls need the lock held).
    if (lvgl_port_lock(0)) {
        ui_rack_init();
        ui_rack_set_duty(FAN_FAILSAFE_DUTY);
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

    // Control loop + knob. No point running either without working PWM.
    if (pwm_ok) {
        s_knob_q = xQueueCreate(16, sizeof(KnobEvent));
        xTaskCreate(control_task, "control", 4096, nullptr, 5, nullptr);

        const encoder_config_t enc_cfg = {
            .gpio_a = KNOB_DATA_A,
            .gpio_b = KNOB_DATA_B,
            .gpio_button = KNOB_KEY,
            .counts_per_detent = ENCODER_COUNTS_PER_DETENT_DEFAULT,
            .glitch_ns = 1000,
        };
        esp_err_t eerr = encoder_init(&enc_cfg, &s_encoder);
        if (eerr == ESP_OK) {
            xTaskCreate(encoder_task, "encoder", 3072, nullptr, 5, nullptr);
        } else {
            ESP_LOGE(kTag, "encoder init failed: %s — knob disabled", esp_err_to_name(eerr));
        }
    }

    // Stream rack telemetry to the HUD over the USB console. It reports each
    // reading's validity, so a missing sensor shows up as temp_ok/rpm_ok=false
    // rather than silence.
    ESP_ERROR_CHECK(telemetry_init(kTelemetryPeriodMs));

    // Wi-Fi + HTTP API (NAS feed in, /status and /metrics out). Not fatal: the
    // fans keep following the rack sensor without it.
    esp_err_t nerr = net_api_start();
    if (nerr != ESP_OK) {
        ESP_LOGE(kTag, "network API failed: %s — running rack-only", esp_err_to_name(nerr));
    }

    ESP_LOGI(kTag, "SpaceLab fan controller booted.");
}
