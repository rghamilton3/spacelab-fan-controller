idf_component_register(
    SRCS "net_api.c"
    INCLUDE_DIRS "."
    REQUIRES esp_wifi esp_netif esp_event esp_http_server esp_timer telemetry nas_input
)
