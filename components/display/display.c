// SH8601 AMOLED bring-up for the LilyGO T-Encoder-Pro over QSPI (ESP-IDF 6).
//
// Uses Espressif's esp_lcd_sh8601 managed component rather than the 5.4-era
// LilyGO C++ driver. The panel's power rail (VCI_EN / GPIO3) must be driven
// high before reset, otherwise the controller never powers up.

#include "display.h"

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_sh8601.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "pin_config.h"

static const char *TAG = "display";

#define LCD_HOST          SPI2_HOST
#define LCD_BIT_PER_PIXEL 16
#define LCD_PCLK_HZ       (40 * 1000 * 1000)  // 40 MHz, matches the reference

// Draw the test pattern in horizontal stripes so the DMA-capable scratch
// buffer stays small (internal RAM).
#define TEST_STRIPE_ROWS  40

// SH8601 QSPI command framing: a parameter write goes out as
// {0x02, 0x00, cmd, 0x00} followed by the data. esp_lcd_panel_io_tx_param()
// does NOT add this — the panel driver wraps every command this way, so any
// command we send directly (e.g. runtime brightness) must wrap it too.
#define SH8601_PARAM_CMD(cmd) ((0x02 << 24) | (((cmd) & 0xFF) << 8))

static esp_lcd_panel_io_handle_t s_io;
static esp_lcd_panel_handle_t s_panel;

// Panel-specific init sequence for the T-Encoder-Pro's DXQ120MYB2416A
// (390x390) SH8601 panel, taken from the LilyGO reference driver. The
// esp_lcd_sh8601 component sends MADCTL + COLMOD itself, then runs this list,
// then esp_lcd_panel_disp_on_off() sends 0x29. Crucially the component never
// issues Sleep Out (0x11) on its own — it MUST be here or the panel stays dark.
static const sh8601_lcd_init_cmd_t s_init_cmds[] = {
    {0x11, NULL, 0, 120},               // Sleep Out (+120ms)
    {0x13, NULL, 0, 0},                 // Normal Display Mode On
    {0x53, (uint8_t[]){0x28}, 1, 0},    // Write CTRL Display: brightness ctrl + dimming
    {0x63, (uint8_t[]){0xFF}, 1, 0},    // Write HBM brightness
    {0x51, (uint8_t[]){0xFF}, 1, 0},    // Write brightness (max)
    {0x58, (uint8_t[]){0x00}, 1, 0},    // Colour enhancement off
    {0x29, NULL, 0, 10},                // Display On (+10ms)
};

esp_err_t display_init(void)
{
    // 1. Power + reset, mirroring the LilyGO reference timing exactly. The
    //    AMOLED needs VCI to settle before reset, and a wide (~100ms) low reset
    //    pulse — esp_lcd's built-in 10ms pulse leaves this panel dark, so we
    //    drive reset manually and hand the driver a no-op reset pin (-1) below.
    gpio_config_t pwr_cfg = {
        .pin_bit_mask = (1ULL << SCREEN_EN) | (1ULL << SCREEN_RST),
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&pwr_cfg), TAG, "EN/RST config failed");

    gpio_set_level(SCREEN_EN, 1);          // VCI_EN high — power the panel
    vTaskDelay(pdMS_TO_TICKS(120));        // let the rail settle

    gpio_set_level(SCREEN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(100));
    gpio_set_level(SCREEN_RST, 0);         // assert reset (active low)
    vTaskDelay(pdMS_TO_TICKS(100));
    gpio_set_level(SCREEN_RST, 1);         // release
    vTaskDelay(pdMS_TO_TICKS(100));

    // 2. QSPI bus.
    ESP_LOGI(TAG, "Initialise QSPI bus");
    const spi_bus_config_t bus_cfg = SH8601_PANEL_BUS_QSPI_CONFIG(
        SCREEN_SCLK, SCREEN_SDIO0, SCREEN_SDIO1, SCREEN_SDIO2, SCREEN_SDIO3,
        DISPLAY_H_RES * 80 * sizeof(uint16_t));
    ESP_RETURN_ON_ERROR(spi_bus_initialize(LCD_HOST, &bus_cfg, SPI_DMA_CH_AUTO),
                        TAG, "spi_bus_initialize failed");

    // 3. Panel IO (QSPI command/data framing).
    ESP_LOGI(TAG, "Install panel IO");
    const esp_lcd_panel_io_spi_config_t io_cfg =
        SH8601_PANEL_IO_QSPI_CONFIG(SCREEN_CS, NULL, NULL);
    ESP_RETURN_ON_ERROR(
        esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_cfg, &s_io),
        TAG, "new_panel_io_spi failed");

    // 4. SH8601 panel — panel-specific init list (s_init_cmds), QSPI mode.
    ESP_LOGI(TAG, "Install SH8601 panel driver");
    const sh8601_vendor_config_t vendor_cfg = {
        .init_cmds = s_init_cmds,
        .init_cmds_size = sizeof(s_init_cmds) / sizeof(s_init_cmds[0]),
        .flags = {
            .use_qspi_interface = 1,
        },
    };
    const esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = -1,  // reset already done manually above
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = LCD_BIT_PER_PIXEL,
        .vendor_config = (void *)&vendor_cfg,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_sh8601(s_io, &panel_cfg, &s_panel),
                        TAG, "new_panel_sh8601 failed");

    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(s_panel), TAG, "init failed");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_disp_on_off(s_panel, true), TAG, "disp_on failed");

    // 5. Raise brightness so the test pattern is visible (init left it at 0).
    ESP_RETURN_ON_ERROR(display_set_brightness(0xFF), TAG, "brightness failed");

    ESP_LOGI(TAG, "SH8601 %dx%d ready", DISPLAY_H_RES, DISPLAY_V_RES);
    return ESP_OK;
}

esp_lcd_panel_handle_t display_panel(void)
{
    return s_panel;
}

esp_lcd_panel_io_handle_t display_io(void)
{
    return s_io;
}

esp_err_t display_set_brightness(uint8_t level)
{
    if (s_io == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    // SH8601: 0x53 = write CTRL display (enable brightness ctrl), 0x51 = brightness.
    // Commands must carry the QSPI write opcode (the driver frames its own the
    // same way) — sending raw 0x53/0x51 here goes out malformed and is ignored.
    const uint8_t ctrl = 0x28;
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(s_io, SH8601_PARAM_CMD(0x53), &ctrl, 1),
                        TAG, "0x53 failed");
    return esp_lcd_panel_io_tx_param(s_io, SH8601_PARAM_CMD(0x51), &level, 1);
}

void display_draw_test_pattern(void)
{
    if (s_panel == NULL) {
        ESP_LOGE(TAG, "panel not initialised");
        return;
    }

    // Four vertical bars; stored big-endian RGB565 (the byte order the panel
    // expects — LVGL achieves the same with lv_draw_sw_rgb565_swap()).
    static const uint16_t bars[4] = {
        __builtin_bswap16(0xF800),  // red
        __builtin_bswap16(0x07E0),  // green
        __builtin_bswap16(0x001F),  // blue
        __builtin_bswap16(0xFFFF),  // white
    };

    const size_t stripe_px = (size_t)DISPLAY_H_RES * TEST_STRIPE_ROWS;
    uint16_t *buf = heap_caps_malloc(stripe_px * sizeof(uint16_t), MALLOC_CAP_DMA);
    if (buf == NULL) {
        ESP_LOGE(TAG, "no DMA memory for test pattern");
        return;
    }

    for (int y = 0; y < DISPLAY_V_RES; y += TEST_STRIPE_ROWS) {
        int rows = DISPLAY_V_RES - y;
        if (rows > TEST_STRIPE_ROWS) {
            rows = TEST_STRIPE_ROWS;
        }
        for (int r = 0; r < rows; r++) {
            for (int x = 0; x < DISPLAY_H_RES; x++) {
                buf[r * DISPLAY_H_RES + x] = bars[x / (DISPLAY_H_RES / 4 + 1)];
            }
        }
        esp_lcd_panel_draw_bitmap(s_panel, 0, y, DISPLAY_H_RES, y + rows, buf);
    }

    heap_caps_free(buf);
    ESP_LOGI(TAG, "test pattern drawn");
}
