// SpaceLab Fan Controller — application entry point.
//
// Scaffolded from the LilyGO T-Encoder-Pro reference, ported to ESP-IDF v6.x.
// This is a minimal board bring-up: it initialises NVS, logs the chip/PSRAM
// info, and runs a heartbeat. Peripheral bring-up (rotary encoder, AMOLED +
// LVGL, fan PWM) hangs off the TODOs below.

#include <cstdio>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_chip_info.h"
#include "esp_psram.h"
#include "esp_system.h"
#include "esp_log.h"
#include "nvs_flash.h"

#include "lvgl.h"

#include "pin_config.h"
#include "display.h"
#include "lvgl_port.h"

namespace {
constexpr char kTag[] = "fan-ctrl";

// Centred "Hello, LVGL!" label — the first proof the LVGL pipeline is live.
// Must run under the LVGL lock since it touches the library off the LVGL task.
void show_hello_world() {
    if (!lvgl_port_lock(0)) {
        ESP_LOGE(kTag, "could not take LVGL lock");
        return;
    }
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_black(), LV_PART_MAIN);

    lv_obj_t *label = lv_label_create(scr);
    lv_label_set_text(label, "Hello, LVGL!");
    lv_obj_set_style_text_color(label, lv_color_hex(0x00E5FF), LV_PART_MAIN);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_24, LV_PART_MAIN);
    lv_obj_center(label);

    lvgl_port_unlock();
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

    ESP_LOGI(kTag, "Pin map — knob A/B/key=%d/%d/%d, buzzer=%d, I2C sda/scl=%d/%d",
             KNOB_DATA_A, KNOB_DATA_B, KNOB_KEY, BUZZER_DATA, IIC_SDA, IIC_SCL);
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

    // Bring up the SH8601 AMOLED, then attach LVGL and draw a hello-world label.
    ESP_ERROR_CHECK(display_init());
    ESP_ERROR_CHECK(lvgl_port_init(display_panel(), display_io()));
    show_hello_world();

    // TODO: bring up the rotary encoder (PCNT on KNOB_DATA_A/B + button on KNOB_KEY).
    // TODO: drive the fan(s) — e.g. LEDC PWM channel(s) for speed control.

    ESP_LOGI(kTag, "SpaceLab fan controller booted.");

    uint32_t beats = 0;
    while (true) {
        ESP_LOGI(kTag, "heartbeat %lu", static_cast<unsigned long>(beats++));
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}
