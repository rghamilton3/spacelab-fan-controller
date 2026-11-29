// The dashboard screen.
//
// A compact "RACK TEMP" readout (recolours by threshold) sits up top for
// context; below it the large "FAN SPEED" percentage — the duty the encoder
// drives — is the hero value, with the measured RPM beneath it as feedback, so
// what you're setting and what the fans are actually doing read at a glance.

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

// Fan-speed (commanded duty) accent: white, so the value you're setting reads as
// the brightest thing on the screen.
#define COLOR_DUTY 0xFFFFFF

static lv_obj_t *s_temp_value;
static lv_obj_t *s_duty_value;
static lv_obj_t *s_rpm_value;
static lv_obj_t *s_mode_value;
static lv_obj_t *s_nas_value;

// Mode line: dim in auto (the normal state), amber while a manual override is
// holding the fans away from the curve.
#define COLOR_MODE_AUTO   COLOR_DIM
#define COLOR_MODE_MANUAL COLOR_WARM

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

// Creates a dimmed section title in `font`, centred at the given vertical offset.
static void make_title(lv_obj_t *scr, const char *text, const lv_font_t *font, int y)
{
    lv_obj_t *title = lv_label_create(scr);
    lv_label_set_text(title, text);
    lv_obj_set_style_text_color(title, lv_color_hex(COLOR_DIM), LV_PART_MAIN);
    lv_obj_set_style_text_font(title, font, LV_PART_MAIN);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, y);
}

void ui_rack_init(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_black(), LV_PART_MAIN);

    // Three stacked readouts, kept within the 390x390 round panel's safe centre:
    // a compact temperature up top, the big fan-speed hero in the middle, and the
    // measured RPM beneath it.
    make_title(scr, "RACK TEMP", &lv_font_montserrat_16, -150);
    s_temp_value = lv_label_create(scr);
    lv_obj_set_style_text_font(s_temp_value, &lv_font_montserrat_24, LV_PART_MAIN);
    lv_obj_align(s_temp_value, LV_ALIGN_CENTER, 0, -118);

    make_title(scr, "FAN SPEED", &lv_font_montserrat_24, -55);
    s_duty_value = lv_label_create(scr);
    lv_obj_set_style_text_font(s_duty_value, &lv_font_montserrat_48, LV_PART_MAIN);
    lv_obj_align(s_duty_value, LV_ALIGN_CENTER, 0, 0);

    s_rpm_value = lv_label_create(scr);
    lv_obj_set_style_text_font(s_rpm_value, &lv_font_montserrat_24, LV_PART_MAIN);
    lv_obj_align(s_rpm_value, LV_ALIGN_CENTER, 0, 78);

    s_mode_value = lv_label_create(scr);
    lv_obj_set_style_text_font(s_mode_value, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_align(s_mode_value, LV_ALIGN_CENTER, 0, 42);

    s_nas_value = lv_label_create(scr);
    lv_obj_set_style_text_font(s_nas_value, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_align(s_nas_value, LV_ALIGN_CENTER, 0, 122);

    ui_rack_set_mode("AUTO", false);
    ui_rack_set_nas(0.0f, 0.0f, false);
    ui_rack_set_temp(0.0f, false);  // start the readouts on their placeholders
    ui_rack_set_duty(0.0f);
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

void ui_rack_set_duty(float percent)
{
    if (s_duty_value == NULL) {
        return;
    }

    if (percent < 0.0f) percent = 0.0f;
    if (percent > 100.0f) percent = 100.0f;

    // Duty is shown as a whole percent; no float formatting needed (see note in
    // ui_rack_set_temp on why lv_label_set_text_fmt is float-free here).
    lv_label_set_text_fmt(s_duty_value, "%d%%", (int)(percent + 0.5f));
    lv_obj_set_style_text_color(s_duty_value, lv_color_hex(COLOR_DUTY), LV_PART_MAIN);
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

void ui_rack_set_mode(const char *text, bool manual)
{
    if (s_mode_value == NULL) {
        return;
    }
    lv_label_set_text(s_mode_value, text ? text : "");
    lv_obj_set_style_text_color(s_mode_value,
                                lv_color_hex(manual ? COLOR_MODE_MANUAL : COLOR_MODE_AUTO),
                                LV_PART_MAIN);
}

void ui_rack_set_nas(float cpu_c, float nvme_c, bool valid)
{
    if (s_nas_value == NULL) {
        return;
    }
    if (!valid) {
        lv_label_set_text(s_nas_value, "NAS --");
        lv_obj_set_style_text_color(s_nas_value, lv_color_hex(COLOR_DIM), LV_PART_MAIN);
        return;
    }
    // Whole degrees are plenty here and keep the line short on the round panel.
    lv_label_set_text_fmt(s_nas_value, "NAS CPU %d" DEG "  NVMe %d" DEG,
                          (int)(cpu_c + 0.5f), (int)(nvme_c + 0.5f));
    lv_obj_set_style_text_color(s_nas_value, lv_color_hex(COLOR_DIM), LV_PART_MAIN);
}
