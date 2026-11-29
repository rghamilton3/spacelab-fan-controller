// Wi-Fi + mDNS + HTTP API — see net_api.h.

#include "net_api.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sdkconfig.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "mdns.h"

#include "nas_input.h"
#include "telemetry.h"

static const char *TAG = "net_api";

// Delay before retrying after a Wi-Fi disconnect. A fixed delay is enough: the
// AP is on the same LAN and a reconnect storm costs nothing here.
#define RECONNECT_DELAY_US (5 * 1000 * 1000)

// Plausible range for a pushed temperature; anything outside is rejected as a
// parsing or sensor error rather than driving the fans.
#define NAS_TEMP_MIN_C (-20.0f)
#define NAS_TEMP_MAX_C (150.0f)

static esp_timer_handle_t s_reconnect_timer;

// The HTTP server runs a single task by default, so handlers can share one
// static response buffer without locking.
static char s_buf[2048];

// ── Wi-Fi ───────────────────────────────────────────────────────────────────

static void reconnect_cb(void *arg)
{
    esp_wifi_connect();
}

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *d = data;
        ESP_LOGW(TAG, "Wi-Fi disconnected (reason %d), retrying in 5 s", d->reason);
        esp_timer_stop(s_reconnect_timer);  // harmless if not running
        esp_timer_start_once(s_reconnect_timer, RECONNECT_DELAY_US);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = data;
        ESP_LOGI(TAG, "Wi-Fi up: " IPSTR " (http://%s.local/status)",
                 IP2STR(&e->ip_info.ip), CONFIG_SPACELAB_HOSTNAME);
    }
}

static esp_err_t wifi_start(void)
{
    esp_err_t err = esp_netif_init();
    if (err != ESP_OK) return err;
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;  // already created is fine

    esp_netif_t *netif = esp_netif_create_default_wifi_sta();
    esp_netif_set_hostname(netif, CONFIG_SPACELAB_HOSTNAME);

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&init);
    if (err != ESP_OK) return err;

    const esp_timer_create_args_t targs = {.callback = reconnect_cb, .name = "wifi_retry"};
    err = esp_timer_create(&targs, &s_reconnect_timer);
    if (err != ESP_OK) return err;

    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL, NULL);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event, NULL, NULL);

    wifi_config_t cfg = {0};
    strlcpy((char *)cfg.sta.ssid, CONFIG_SPACELAB_WIFI_SSID, sizeof(cfg.sta.ssid));
    strlcpy((char *)cfg.sta.password, CONFIG_SPACELAB_WIFI_PASSWORD, sizeof(cfg.sta.password));

    err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err != ESP_OK) return err;
    err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
    if (err != ESP_OK) return err;
    err = esp_wifi_start();
    if (err != ESP_OK) return err;
    // USB-powered, so trade the modem-sleep savings for prompt HTTP replies.
    esp_wifi_set_ps(WIFI_PS_NONE);
    return ESP_OK;
}

static void mdns_start(void)
{
    if (mdns_init() != ESP_OK) {
        ESP_LOGW(TAG, "mDNS init failed — reach the controller by IP instead");
        return;
    }
    mdns_hostname_set(CONFIG_SPACELAB_HOSTNAME);
    mdns_instance_name_set("SpaceLab fan controller");
    mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);
}

// ── HTTP handlers ───────────────────────────────────────────────────────────

static const char *jb(bool v) { return v ? "true" : "false"; }

static esp_err_t status_get(httpd_req_t *req)
{
    telemetry_snapshot_t t;
    telemetry_snapshot(&t);
    int n = snprintf(s_buf, sizeof(s_buf),
        "{\"up_s\":%.3f,"
        "\"rack\":{\"temp_c\":%.2f,\"ok\":%s},"
        "\"fan\":{\"duty\":%.0f,\"target\":%.0f,\"rpm\":%.0f,\"rpm_ok\":%s,"
        "\"mode\":\"%s\",\"src\":\"%s\",\"override_s\":%lu},"
        "\"nas\":{\"ok\":%s,\"cpu_c\":%.1f,\"nvme_c\":%.1f,\"age_s\":%.1f}}\n",
        t.up_s,
        t.temp_c, jb(t.temp_ok),
        t.duty, t.target, t.rpm, jb(t.rpm_ok),
        t.mode, t.src, (unsigned long)t.override_left_s,
        jb(t.nas_ok), t.nas_cpu_c, t.nas_nvme_c, t.nas_age_s);
    if (n < 0 || n >= (int)sizeof(s_buf)) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "overflow");
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, s_buf, n);
}

// Appends one gauge (HELP + TYPE + sample) to s_buf at *off.
static void gauge(int *off, const char *name, const char *help, const char *labels, double v)
{
    if (*off < 0 || *off >= (int)sizeof(s_buf)) return;
    int n = snprintf(s_buf + *off, sizeof(s_buf) - *off,
                     "# HELP %s %s\n# TYPE %s gauge\n%s%s %.3f\n",
                     name, help, name, name, labels ? labels : "", v);
    *off = (n < 0) ? -1 : *off + n;
}

static esp_err_t metrics_get(httpd_req_t *req)
{
    telemetry_snapshot_t t;
    telemetry_snapshot(&t);
    char mode_label[32];
    snprintf(mode_label, sizeof(mode_label), "{mode=\"%s\",src=\"%s\"}", t.mode, t.src);

    int off = 0;
    gauge(&off, "spacelab_fan_uptime_seconds", "Controller uptime.", NULL, t.up_s);
    gauge(&off, "spacelab_fan_rack_temp_ok", "1 if the rack sensor read succeeded.", NULL, t.temp_ok);
    if (t.temp_ok) {
        gauge(&off, "spacelab_fan_rack_temp_celsius", "Rack ambient (TMP117).", NULL, t.temp_c);
    }
    gauge(&off, "spacelab_fan_duty_percent", "Commanded fan duty.", NULL, t.duty);
    gauge(&off, "spacelab_fan_target_percent", "Automatic-mode target duty.", NULL, t.target);
    if (t.rpm_ok) {
        gauge(&off, "spacelab_fan_rpm", "Hub slot-1 fan speed.", NULL, t.rpm);
    }
    gauge(&off, "spacelab_fan_control_info", "Current mode and winning input.", mode_label, 1);
    gauge(&off, "spacelab_fan_override_seconds", "Seconds left on a manual override.", NULL,
          t.override_left_s);
    gauge(&off, "spacelab_fan_nas_fresh", "1 if a fresh NAS sample is in use.", NULL, t.nas_ok);
    if (t.nas_age_s >= 0.0f) {
        gauge(&off, "spacelab_fan_nas_age_seconds", "Age of the last NAS sample.", NULL,
              t.nas_age_s);
        gauge(&off, "spacelab_fan_nas_cpu_celsius", "Last NAS CPU package temp.", NULL,
              t.nas_cpu_c);
        gauge(&off, "spacelab_fan_nas_nvme_celsius", "Last hottest NAS NVMe composite.", NULL,
              t.nas_nvme_c);
    }
    if (off < 0 || off >= (int)sizeof(s_buf)) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "overflow");
    }
    httpd_resp_set_type(req, "text/plain; version=0.0.4");
    return httpd_resp_send(req, s_buf, off);
}

// Constant-time comparison so the token can't be guessed byte by byte.
static bool token_ok(const char *got)
{
    const char *want = CONFIG_SPACELAB_API_TOKEN;
    size_t lw = strlen(want), lg = strlen(got);
    unsigned diff = (unsigned)(lw ^ lg);
    for (size_t i = 0; i < lw; i++) {
        diff |= (unsigned)(want[i] ^ (i < lg ? got[i] : 0));
    }
    return diff == 0;
}

static bool parse_temp(const char *body, const char *key, float *out)
{
    char v[16];
    if (httpd_query_key_value(body, key, v, sizeof(v)) != ESP_OK) return false;
    char *end = NULL;
    float f = strtof(v, &end);
    if (end == v || *end != '\0' || !isfinite(f)) return false;
    if (f < NAS_TEMP_MIN_C || f > NAS_TEMP_MAX_C) return false;
    *out = f;
    return true;
}

static esp_err_t nas_post(httpd_req_t *req)
{
    if (CONFIG_SPACELAB_API_TOKEN[0] == '\0') {
        return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "no API token configured");
    }
    char tok[80] = {0};
    if (httpd_req_get_hdr_value_str(req, "X-Fan-Token", tok, sizeof(tok)) != ESP_OK ||
        !token_ok(tok)) {
        return httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "bad token");
    }

    char body[128];
    if (req->content_len == 0 || req->content_len >= sizeof(body)) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body size");
    }
    size_t got = 0;
    while (got < req->content_len) {
        int r = httpd_req_recv(req, body + got, req->content_len - got);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (r <= 0) return ESP_FAIL;
        got += (size_t)r;
    }
    body[got] = '\0';

    float cpu, nvme;
    if (!parse_temp(body, "cpu_c", &cpu) || !parse_temp(body, "nvme_c", &nvme)) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "need cpu_c and nvme_c");
    }
    nas_input_set(cpu, nvme);

    httpd_resp_set_status(req, "204 No Content");
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t http_start(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 6144;
    httpd_handle_t h = NULL;
    esp_err_t err = httpd_start(&h, &cfg);
    if (err != ESP_OK) return err;

    const httpd_uri_t uris[] = {
        {.uri = "/status",  .method = HTTP_GET,  .handler = status_get},
        {.uri = "/metrics", .method = HTTP_GET,  .handler = metrics_get},
        {.uri = "/nas",     .method = HTTP_POST, .handler = nas_post},
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) {
        httpd_register_uri_handler(h, &uris[i]);
    }
    return ESP_OK;
}

// ── Entry point ─────────────────────────────────────────────────────────────

esp_err_t net_api_start(void)
{
    if (CONFIG_SPACELAB_WIFI_SSID[0] == '\0') {
        ESP_LOGW(TAG, "no Wi-Fi SSID configured — running rack-only, no HTTP API");
        return ESP_OK;
    }
    if (CONFIG_SPACELAB_API_TOKEN[0] == '\0') {
        ESP_LOGW(TAG, "no API token configured — POST /nas will be refused");
    }

    esp_err_t err = wifi_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Wi-Fi start failed: %s", esp_err_to_name(err));
        return err;
    }
    mdns_start();
    err = http_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "HTTP server start failed: %s", esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "joining \"%s\" as %s", CONFIG_SPACELAB_WIFI_SSID, CONFIG_SPACELAB_HOSTNAME);
    return ESP_OK;
}
