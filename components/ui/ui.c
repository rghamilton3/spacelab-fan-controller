// The dashboard screen.
//
// A "RACK TEMP" title above a large °C readout that recolours by threshold, then
// a "FAN RPM" block below it, so the rack's health and the fans' state both read
// at a glance from across the room.

#include "ui.h"

#include <stdio.h>

#include "lvgl.h"

// UTF-8 degree sign (U+00B0); present in LVGL's built-in Montserrat fonts.
#define DEG "\xC2\xB0"

// Threshold accent colours (loosely tracking ASHRAE inlet guidance). Tune here.
#define COLOR_COOL 0x00E5FF  // cyan   — below WARM_C
#define COLOR_WARM 0xFFB300  // amber  — WARM_C .. HOT_C
#define COLOR_HOT  0xFF3B30  // red    — at/above HOT_C
#define COLOR_DIM  0x6B7280  // gray   — title / no-data placeholder

#define WARM_C 25.0f
#define HOT_C  32.0f

// Fan RPM accent: cyan while spinning, gray when stalled (valid 0 RPM).
#define COLOR_RPM 0x00E5FF

static lv_obj_t *s_temp_value;
static lv_obj_t *s_rpm_value;

static lv_color_t temp_color(float c)
{
    if (c >= HOT_C) {
        return lv_color_hex(COLOR_HOT);
    }
    if (c >= WARM_C) {
        return lv_color_hex(COLOR_WARM);
    }
    return lv_color_hex(COLOR_COOL);
}

// Creates a dimmed section title centred at the given vertical offset.
static void make_title(lv_obj_t *scr, const char *text, int y)
{
    lv_obj_t *title = lv_label_create(scr);
    lv_label_set_text(title, text);
    lv_obj_set_style_text_color(title, lv_color_hex(COLOR_DIM), LV_PART_MAIN);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_24, LV_PART_MAIN);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, y);
}

void ui_rack_init(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_black(), LV_PART_MAIN);

    // Two stacked readouts, kept within the 390x390 round panel's safe centre.
    make_title(scr, "RACK TEMP", -120);
    s_temp_value = lv_label_create(scr);
    lv_obj_set_style_text_font(s_temp_value, &lv_font_montserrat_48, LV_PART_MAIN);
    lv_obj_align(s_temp_value, LV_ALIGN_CENTER, 0, -75);

    make_title(scr, "FAN RPM", 40);
    s_rpm_value = lv_label_create(scr);
    lv_obj_set_style_text_font(s_rpm_value, &lv_font_montserrat_48, LV_PART_MAIN);
    lv_obj_align(s_rpm_value, LV_ALIGN_CENTER, 0, 85);

    ui_rack_set_temp(0.0f, false);  // start both on the placeholder
    ui_rack_set_rpm(0.0f, false);
}

void ui_rack_set_temp(float celsius, bool valid)
{
    if (s_temp_value == NULL) {
        return;
    }

    if (!valid) {
        lv_label_set_text(s_temp_value, "--.- " DEG "C");
        lv_obj_set_style_text_color(s_temp_value, lv_color_hex(COLOR_DIM), LV_PART_MAIN);
        return;
    }

    // Format with the C library (newlib) rather than lv_label_set_text_fmt: the
    // latter routes through lv_snprintf, which has no float support unless
    // CONFIG_LV_SPRINTF_USE_FLOAT is enabled.
    char buf[16];
    snprintf(buf, sizeof(buf), "%.1f " DEG "C", celsius);
    lv_label_set_text(s_temp_value, buf);
    lv_obj_set_style_text_color(s_temp_value, temp_color(celsius), LV_PART_MAIN);
}

void ui_rack_set_rpm(float rpm, bool valid)
{
    if (s_rpm_value == NULL) {
        return;
    }

    if (!valid) {
        lv_label_set_text(s_rpm_value, "---- RPM");
        lv_obj_set_style_text_color(s_rpm_value, lv_color_hex(COLOR_DIM), LV_PART_MAIN);
        return;
    }

    // RPM is integer-valued; no float formatting needed (see note above).
    lv_label_set_text_fmt(s_rpm_value, "%d RPM", (int)(rpm + 0.5f));
    // Cyan while spinning; gray when stalled so a stopped fan still reads as a
    // real (not missing) measurement.
    lv_color_t color = (rpm >= 1.0f) ? lv_color_hex(COLOR_RPM) : lv_color_hex(COLOR_DIM);
    lv_obj_set_style_text_color(s_rpm_value, color, LV_PART_MAIN);
}
