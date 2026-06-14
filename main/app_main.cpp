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
#include "ui.h"

namespace {
constexpr char kTag[] = "fan-ctrl";

// How often we sample the rack temperature and refresh the UI.
constexpr TickType_t kTempPeriod = pdMS_TO_TICKS(1000);

tmp117_handle_t s_tmp117 = nullptr;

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

    // TODO: bring up the rotary encoder (PCNT on KNOB_DATA_A/B + button on KNOB_KEY).
    // TODO: drive the fan(s) — e.g. LEDC PWM channel(s) for speed control.

    ESP_LOGI(kTag, "SpaceLab fan controller booted.");
}
