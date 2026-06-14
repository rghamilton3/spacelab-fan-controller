// Fan PWM speed control via the ESP32-S3 LEDC peripheral.
//
// The ARCTIC Case Fan Hub broadcasts one PWM signal to every fan port, so a
// single LEDC channel controls all fans together (ganged). The output is a
// 25 kHz square wave whose duty cycle sets speed; Noctua 4-pin fans read the
// duty directly (0% = stopped, 100% = full speed).
//
// Wiring: this GPIO -> the hub's PWM input (motherboard plug pin 4). 3.3 V logic
// is within the Noctua PWM input threshold. Ground is already shared with the hub.

#include "fan_pwm.h"

#include <math.h>

#include "driver/ledc.h"
#include "esp_check.h"
#include "esp_log.h"

static const char *TAG = "fan_pwm";

#define FAN_PWM_MODE       LEDC_LOW_SPEED_MODE
#define FAN_PWM_TIMER      LEDC_TIMER_0
#define FAN_PWM_CHANNEL    LEDC_CHANNEL_0
#define FAN_PWM_RES        LEDC_TIMER_11_BIT   // 2048 steps; 2048 * 25 kHz < 80 MHz
#define FAN_PWM_DUTY_FULL  (1u << 11)          // 100% = constant high

static bool  s_inited = false;
static float s_percent = 0.0f;

esp_err_t fan_pwm_init(int gpio, uint32_t freq_hz)
{
    ESP_RETURN_ON_FALSE(gpio >= 0, ESP_ERR_INVALID_ARG, TAG, "bad gpio");
    if (freq_hz == 0) freq_hz = FAN_PWM_FREQ_HZ_DEFAULT;

    const ledc_timer_config_t timer_cfg = {
        .speed_mode = FAN_PWM_MODE,
        .timer_num = FAN_PWM_TIMER,
        .duty_resolution = FAN_PWM_RES,
        .freq_hz = freq_hz,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer_cfg), TAG, "timer config (freq %lu)",
                        (unsigned long)freq_hz);

    const ledc_channel_config_t chan_cfg = {
        .gpio_num = gpio,
        .speed_mode = FAN_PWM_MODE,
        .channel = FAN_PWM_CHANNEL,
        .timer_sel = FAN_PWM_TIMER,
        .duty = 0,        // start stopped
        .hpoint = 0,
    };
    ESP_RETURN_ON_ERROR(ledc_channel_config(&chan_cfg), TAG, "channel config");

    s_inited = true;
    s_percent = 0.0f;
    ESP_LOGI(TAG, "PWM on GPIO%d at %lu Hz, starting at 0%%", gpio, (unsigned long)freq_hz);
    return ESP_OK;
}

esp_err_t fan_pwm_set_percent(float percent)
{
    ESP_RETURN_ON_FALSE(s_inited, ESP_ERR_INVALID_STATE, TAG, "not initialised");

    if (percent < 0.0f) percent = 0.0f;
    if (percent > 100.0f) percent = 100.0f;

    uint32_t duty = (uint32_t)lroundf(percent / 100.0f * (float)FAN_PWM_DUTY_FULL);

    ESP_RETURN_ON_ERROR(ledc_set_duty(FAN_PWM_MODE, FAN_PWM_CHANNEL, duty), TAG, "set duty");
    ESP_RETURN_ON_ERROR(ledc_update_duty(FAN_PWM_MODE, FAN_PWM_CHANNEL), TAG, "update duty");

    s_percent = percent;
    return ESP_OK;
}

float fan_pwm_get_percent(void)
{
    return s_percent;
}
