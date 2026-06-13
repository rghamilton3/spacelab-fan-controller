#pragma once

#include "esp_err.h"
#include "esp_lcd_types.h"

#ifdef __cplusplus
extern "C" {
#endif

// Panel geometry — SH8601 AMOLED on the T-Encoder-Pro (1.2" round, RGB565).
#define DISPLAY_H_RES 390
#define DISPLAY_V_RES 390

// Brings up the QSPI bus, the SH8601 panel, powers the panel rail (VCI_EN),
// turns the display on and sets a default brightness. Call once at startup.
esp_err_t display_init(void);

// Handle to the initialised panel (NULL before display_init() succeeds).
// Use with esp_lcd_panel_draw_bitmap() to push RGB565 pixels.
esp_lcd_panel_handle_t display_panel(void);

// Handle to the panel's QSPI IO channel (NULL before display_init() succeeds).
// Needed to register the "colour transfer done" event that LVGL uses to know a
// flush has landed, and to send raw SH8601 commands.
esp_lcd_panel_io_handle_t display_io(void);

// Set AMOLED brightness (0 = off, 255 = max) via the SH8601 0x51 register.
esp_err_t display_set_brightness(uint8_t level);

// Fills the screen with four vertical colour bars — a quick "is it alive?"
// check that exercises the draw path. Safe to remove once the UI exists.
void display_draw_test_pattern(void);

#ifdef __cplusplus
}
#endif
