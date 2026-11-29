// Rack telemetry emitter — see telemetry.h for the wire protocol.
//
// The sampling tasks (temp/tach/control) each own one reading and call the
// telemetry_set_*() setters as new values arrive. A single telemetry task holds
// the latest of each behind a spinlock and prints one framed line per period.
// Keeping the emit on its own task (rather than printing from each sampler)
// means one line carries a consistent snapshot of all readings, and the line is
// written with a single printf so it is as close to atomic as the USB console
// allows. The host still CRC-checks every line because a log message from
// another task can interleave between our buffer flushes.
//
// The same state also backs the HTTP /status and /metrics views via
// telemetry_snapshot().

#include "telemetry.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_timer.h"
#include "esp_log.h"

static const char *TAG = "telemetry";

// Latest reading of each channel, guarded by `lock`. The setters run on the
// sampling tasks; readers snapshot under the same lock. A spinlock is fine
// here — the critical sections only copy a few scalars and short strings.
static struct {
    portMUX_TYPE lock;
    telemetry_snapshot_t s;
    bool started;   // guards against a double telemetry_init()
} s_state = {
    .lock = portMUX_INITIALIZER_UNLOCKED,
    .s = {
        .mode = "auto",
        .src = "rack",
        .nas_age_s = -1.0f,
    },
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

void telemetry_snapshot(telemetry_snapshot_t *out) {
    portENTER_CRITICAL(&s_state.lock);
    *out = s_state.s;
    portEXIT_CRITICAL(&s_state.lock);
    out->up_s = (double)esp_timer_get_time() / 1e6;
}

static const char *b(bool v) { return v ? "true" : "false"; }

static void telemetry_task(void *arg) {
    const TickType_t period = (TickType_t)(uintptr_t)arg;

    while (true) {
        vTaskDelay(period);

        // Snapshot every channel under the lock so one line is internally
        // consistent, then do the formatting and (slow) printf outside it.
        telemetry_snapshot_t t;
        portENTER_CRITICAL(&s_state.lock);
        t = s_state.s;
        t.seq = ++s_state.s.seq;
        portEXIT_CRITICAL(&s_state.lock);

        // Uptime as fractional seconds (%.3f) keeps formatting to %f, which the
        // ESP-IDF nano printf supports, and sidesteps 64-bit integer printf.
        t.up_s = (double)esp_timer_get_time() / 1e6;

        char json[384];
        int n = snprintf(json, sizeof(json),
            "{\"seq\":%lu,\"up_s\":%.3f,\"temp_c\":%.2f,\"temp_ok\":%s,"
            "\"rpm\":%ld,\"rpm_ok\":%s,\"duty\":%ld,\"quiet\":%s,"
            "\"mode\":\"%s\",\"src\":\"%s\",\"target\":%ld,\"override_s\":%lu,"
            "\"nas_ok\":%s,\"nas_cpu_c\":%.1f,\"nas_nvme_c\":%.1f,\"nas_age_s\":%.1f}",
            (unsigned long)t.seq, t.up_s,
            t.temp_c, b(t.temp_ok),
            lroundf(t.rpm), b(t.rpm_ok),
            lroundf(t.duty), b(t.quiet),
            t.mode, t.src, lroundf(t.target), (unsigned long)t.override_left_s,
            b(t.nas_ok), t.nas_cpu_c, t.nas_nvme_c, t.nas_age_s);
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

    BaseType_t ok = xTaskCreate(telemetry_task, "telemetry", 4096,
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
    s_state.s.temp_c  = celsius;
    s_state.s.temp_ok = ok;
    portEXIT_CRITICAL(&s_state.lock);
}

void telemetry_set_rpm(float rpm, bool ok) {
    portENTER_CRITICAL(&s_state.lock);
    s_state.s.rpm    = rpm;
    s_state.s.rpm_ok = ok;
    portEXIT_CRITICAL(&s_state.lock);
}

void telemetry_set_duty(float duty_pct, bool quiet) {
    portENTER_CRITICAL(&s_state.lock);
    s_state.s.duty  = duty_pct;
    s_state.s.quiet = quiet;
    portEXIT_CRITICAL(&s_state.lock);
}

void telemetry_set_control(const char *mode, const char *src, float target_pct,
                           uint32_t override_left_s) {
    // Copy outside the critical section, then publish.
    char m[sizeof(s_state.s.mode)];
    char s[sizeof(s_state.s.src)];
    strlcpy(m, mode ? mode : "?", sizeof(m));
    strlcpy(s, src ? src : "?", sizeof(s));
    portENTER_CRITICAL(&s_state.lock);
    memcpy(s_state.s.mode, m, sizeof(m));
    memcpy(s_state.s.src, s, sizeof(s));
    s_state.s.target = target_pct;
    s_state.s.override_left_s = override_left_s;
    portEXIT_CRITICAL(&s_state.lock);
}

void telemetry_set_nas(bool ok, float cpu_c, float nvme_c, float age_s) {
    portENTER_CRITICAL(&s_state.lock);
    s_state.s.nas_ok     = ok;
    s_state.s.nas_cpu_c  = cpu_c;
    s_state.s.nas_nvme_c = nvme_c;
    s_state.s.nas_age_s  = age_s;
    portEXIT_CRITICAL(&s_state.lock);
}
