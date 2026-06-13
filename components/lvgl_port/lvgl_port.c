// Minimal LVGL 9 port for the SH8601 AMOLED on the T-Encoder-Pro.
//
// Deliberately hand-rolled rather than pulling in esp_lvgl_port, to keep the
// display path transparent and match the bring-up style in components/display.
// Responsibilities:
//   * partial-render draw buffers in internal DMA RAM (two, for tear-free flush)
//   * a flush callback that byte-swaps RGB565 then DMAs the area to the panel
//   * the panel's colour-trans-done event -> lv_display_flush_ready()
//   * an even-coordinate rounder (the SH8601 rejects odd window bounds)
//   * the LVGL tick (lv_tick) and the lv_timer_handler() task, guarded by a mutex

#include "lvgl_port.h"

#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "lvgl.h"

#include "display.h"  // DISPLAY_H_RES / DISPLAY_V_RES

static const char *TAG = "lvgl_port";

// Partial render: each buffer holds this many full-width lines (~1/10 screen).
// 390 x 39 x 2 B = ~30 KB per buffer; two of them fit comfortably in internal RAM.
#define LVGL_BUF_LINES   39

#define LVGL_TICK_PERIOD_MS  2
#define LVGL_TASK_STACK      6144
#define LVGL_TASK_PRIO       2
// Bounds for the sleep between lv_timer_handler() calls (it suggests the next
// deadline; we clamp so we neither spin nor sleep through animations).
#define LVGL_TASK_MIN_MS     1
#define LVGL_TASK_MAX_MS     16

static esp_lcd_panel_handle_t s_panel;
static SemaphoreHandle_t s_mutex;  // recursive: guards all LVGL access

// Fired (in ISR context) when a draw_bitmap DMA completes — tells LVGL the
// buffer is free so it can render the next area.
static bool on_color_trans_done(esp_lcd_panel_io_handle_t io,
                                esp_lcd_panel_io_event_data_t *edata,
                                void *user_ctx)
{
    lv_display_flush_ready((lv_display_t *)user_ctx);
    return false;
}

// The SH8601 only accepts even-aligned column/row windows. Grow each invalidated
// area outward to even x1/y1 and odd x2/y2 so width and height are always even.
static void rounder_cb(lv_event_t *e)
{
    lv_area_t *area = (lv_area_t *)lv_event_get_param(e);
    area->x1 &= ~1;
    area->y1 &= ~1;
    area->x2 |= 1;
    area->y2 |= 1;
}

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    const int w = area->x2 - area->x1 + 1;
    const int h = area->y2 - area->y1 + 1;

    // LVGL renders little-endian RGB565; the panel wants big-endian. Swap in
    // place (same fix the test pattern bakes in with __builtin_bswap16).
    lv_draw_sw_rgb565_swap(px_map, (uint32_t)w * h);

    // draw_bitmap end coords are exclusive; the trans-done callback above calls
    // lv_display_flush_ready(), so we do NOT call it here.
    esp_lcd_panel_draw_bitmap(s_panel, area->x1, area->y1,
                              area->x2 + 1, area->y2 + 1, px_map);
}

static uint32_t tick_get_cb(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static void lvgl_task(void *arg)
{
    ESP_LOGI(TAG, "LVGL task started");
    while (true) {
        uint32_t next_ms = LVGL_TASK_MAX_MS;
        if (lvgl_port_lock(0)) {
            next_ms = lv_timer_handler();
            lvgl_port_unlock();
        }
        if (next_ms < LVGL_TASK_MIN_MS) {
            next_ms = LVGL_TASK_MIN_MS;
        } else if (next_ms > LVGL_TASK_MAX_MS) {
            next_ms = LVGL_TASK_MAX_MS;
        }
        vTaskDelay(pdMS_TO_TICKS(next_ms));
    }
}

bool lvgl_port_lock(uint32_t timeout_ms)
{
    TickType_t ticks = (timeout_ms == 0) ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
    return xSemaphoreTakeRecursive(s_mutex, ticks) == pdTRUE;
}

void lvgl_port_unlock(void)
{
    xSemaphoreGiveRecursive(s_mutex);
}

esp_err_t lvgl_port_init(esp_lcd_panel_handle_t panel, esp_lcd_panel_io_handle_t io)
{
    ESP_RETURN_ON_FALSE(panel && io, ESP_ERR_INVALID_ARG, TAG, "null panel/io");
    s_panel = panel;

    s_mutex = xSemaphoreCreateRecursiveMutex();
    ESP_RETURN_ON_FALSE(s_mutex, ESP_ERR_NO_MEM, TAG, "mutex alloc failed");

    lv_init();

    // Drive LVGL's clock from the system timer (no extra esp_timer needed).
    lv_tick_set_cb(tick_get_cb);

    lv_display_t *disp = lv_display_create(DISPLAY_H_RES, DISPLAY_V_RES);
    ESP_RETURN_ON_FALSE(disp, ESP_ERR_NO_MEM, TAG, "lv_display_create failed");

    const size_t buf_px = (size_t)DISPLAY_H_RES * LVGL_BUF_LINES;
    const size_t buf_bytes = buf_px * sizeof(uint16_t);
    void *buf1 = heap_caps_malloc(buf_bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    void *buf2 = heap_caps_malloc(buf_bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    ESP_RETURN_ON_FALSE(buf1 && buf2, ESP_ERR_NO_MEM, TAG, "draw buffer alloc failed");

    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(disp, buf1, buf2, buf_bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush_cb);
    lv_display_add_event_cb(disp, rounder_cb, LV_EVENT_INVALIDATE_AREA, NULL);

    const esp_lcd_panel_io_callbacks_t io_cbs = {
        .on_color_trans_done = on_color_trans_done,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_register_event_callbacks(io, &io_cbs, disp),
                        TAG, "register trans-done callback failed");

    BaseType_t ok = xTaskCreate(lvgl_task, "lvgl", LVGL_TASK_STACK, NULL,
                                LVGL_TASK_PRIO, NULL);
    ESP_RETURN_ON_FALSE(ok == pdPASS, ESP_ERR_NO_MEM, TAG, "lvgl task create failed");

    ESP_LOGI(TAG, "LVGL %d.%d bound to %dx%d panel",
             lv_version_major(), lv_version_minor(), DISPLAY_H_RES, DISPLAY_V_RES);
    return ESP_OK;
}
