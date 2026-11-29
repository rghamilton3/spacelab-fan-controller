#pragma once

// Wi-Fi station + mDNS + a small HTTP API:
//
//   GET  /status   JSON snapshot of every channel (same fields as telemetry)
//   GET  /metrics  Prometheus text exposition of the same
//   POST /nas      NAS temperature feed. Body is form-encoded:
//                    cpu_c=68.0&nvme_c=62.0
//                  and needs header X-Fan-Token: <CONFIG_SPACELAB_API_TOKEN>.
//                  204 on success.
//
// Configured through Kconfig (CONFIG_SPACELAB_*), normally from the gitignored
// sdkconfig.secrets. With no SSID configured this does nothing and the
// controller runs rack-only.

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Requires nvs_flash_init() first. Returns ESP_OK without starting anything
// when no SSID is configured. Connection happens in the background and
// retries forever; the HTTP server starts immediately and answers once an IP
// is up.
esp_err_t net_api_start(void);

#ifdef __cplusplus
}
#endif
