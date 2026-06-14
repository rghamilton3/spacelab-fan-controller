// Rack telemetry emitter — see telemetry.h for the wire protocol.
//
// The sampling tasks (temp/tach/encoder) each own one reading and call the
// telemetry_set_*() setters as new values arrive. A single telemetry task holds
// the latest of each behind a spinlock and prints one framed line per period.
// Keeping the emit on its own task (rather than printing from each sampler)
// means one line carries a consistent snapshot of all three readings, and the
// line is written with a single printf so it is as close to atomic as the USB
// console allows. The host still CRC-checks every line because a log message
// from another task can interleave between our buffer flushes.

#include "telemetry.h"

#include <math.h>
#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_timer.h"
#include "esp_log.h"

static const char *TAG = "telemetry";

// Latest reading of each channel, guarded by `lock`. The setters run on the
// sampling tasks; the telemetry task snapshots under the same lock. A spinlock
// is fine here — the critical sections only copy a few scalars.
static struct {
    portMUX_TYPE lock;
    float    temp_c;
    bool     temp_ok;
    float    rpm;
    bool     rpm_ok;
    float    duty;
    bool     quiet;
    uint32_t seq;
    bool     started;   // guards against a double telemetry_init()
} s_state = {
    .lock = portMUX_INITIALIZER_UNLOCKED,
};

// CRC-8, polynomial 0x07, init 0x00 — the same parameters documented in
// telemetry.h so the host can reproduce it. Computed over the JSON body only.
static uint8_t crc8(const char *data, size_t len) {
    uint8_t crc = 0x00;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint8_t)data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x07) : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

static void telemetry_task(void *arg) {
    const TickType_t period = (TickType_t)(uintptr_t)arg;

    while (true) {
        vTaskDelay(period);

        // Snapshot every channel under the lock so one line is internally
        // consistent, then do the formatting and (slow) printf outside it.
        float temp_c, rpm, duty;
        bool temp_ok, rpm_ok, quiet;
        uint32_t seq;
        portENTER_CRITICAL(&s_state.lock);
        temp_c  = s_state.temp_c;
        temp_ok = s_state.temp_ok;
        rpm     = s_state.rpm;
        rpm_ok  = s_state.rpm_ok;
        duty    = s_state.duty;
        quiet   = s_state.quiet;
        seq     = ++s_state.seq;
        portEXIT_CRITICAL(&s_state.lock);

        // Uptime as fractional seconds (%.3f) keeps formatting to %f, which the
        // ESP-IDF nano printf supports, and sidesteps 64-bit integer printf.
        double up_s = (double)esp_timer_get_time() / 1e6;

        char json[192];
        int n = snprintf(json, sizeof(json),
            "{\"seq\":%lu,\"up_s\":%.3f,\"temp_c\":%.2f,\"temp_ok\":%s,"
            "\"rpm\":%ld,\"rpm_ok\":%s,\"duty\":%ld,\"quiet\":%s}",
            (unsigned long)seq, up_s,
            temp_c, temp_ok ? "true" : "false",
            lroundf(rpm), rpm_ok ? "true" : "false",
            lroundf(duty), quiet ? "true" : "false");
        if (n < 0 || n >= (int)sizeof(json)) {
            ESP_LOGW(TAG, "telemetry line truncated (n=%d) — skipping", n);
            continue;
        }

        // One write for the whole line; the host's CRC check covers the rest.
        printf(TELEMETRY_PREFIX "%s*%02X\n", json, crc8(json, (size_t)n));
    }
}

esp_err_t telemetry_init(uint32_t period_ms) {
    portENTER_CRITICAL(&s_state.lock);
    bool already = s_state.started;
    s_state.started = true;
    portEXIT_CRITICAL(&s_state.lock);
    if (already) {
        return ESP_OK;  // idempotent
    }

    if (period_ms == 0) {
        period_ms = TELEMETRY_PERIOD_MS_DEFAULT;
    }
    TickType_t period = pdMS_TO_TICKS(period_ms);
    if (period == 0) {
        period = 1;  // never busy-spin if the period rounds below one tick
    }

    BaseType_t ok = xTaskCreate(telemetry_task, "telemetry", 3072,
                                (void *)(uintptr_t)period, 3, NULL);
    if (ok != pdPASS) {
        portENTER_CRITICAL(&s_state.lock);
        s_state.started = false;  // allow a retry
        portEXIT_CRITICAL(&s_state.lock);
        ESP_LOGE(TAG, "failed to start telemetry task");
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "telemetry streaming every %lu ms", (unsigned long)period_ms);
    return ESP_OK;
}

void telemetry_set_temp(float celsius, bool ok) {
    portENTER_CRITICAL(&s_state.lock);
    s_state.temp_c  = celsius;
    s_state.temp_ok = ok;
    portEXIT_CRITICAL(&s_state.lock);
}

void telemetry_set_rpm(float rpm, bool ok) {
    portENTER_CRITICAL(&s_state.lock);
    s_state.rpm    = rpm;
    s_state.rpm_ok = ok;
    portEXIT_CRITICAL(&s_state.lock);
}

void telemetry_set_duty(float duty_pct, bool quiet) {
    portENTER_CRITICAL(&s_state.lock);
    s_state.duty  = duty_pct;
    s_state.quiet = quiet;
    portEXIT_CRITICAL(&s_state.lock);
}
