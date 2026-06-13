#pragma once

#include "esp_err.h"
#include "esp_lcd_types.h"

#ifdef __cplusplus
extern "C" {
#endif

// Binds LVGL 9 to an already-initialised esp_lcd panel: allocates draw buffers,
// wires the flush callback (with RGB565 byte-swap for the SH8601), registers the
// "transfer done" event, starts the LVGL tick, and spawns the LVGL task that
// runs lv_timer_handler(). Call once, after display_init().
//
// `panel` and `io` are the handles from display_panel() / display_io().
esp_err_t lvgl_port_init(esp_lcd_panel_handle_t panel, esp_lcd_panel_io_handle_t io);

// LVGL is not thread-safe: every call into the library (creating widgets,
// changing properties) from a task other than the LVGL task must be wrapped in
// lvgl_port_lock()/lvgl_port_unlock(). Returns false if the lock could not be
// taken within `timeout_ms` (use 0 to wait forever).
bool lvgl_port_lock(uint32_t timeout_ms);
void lvgl_port_unlock(void);

#ifdef __cplusplus
}
#endif
