idf_component_register(
    SRCS "app_main.cpp"
    INCLUDE_DIRS "."
    REQUIRES board display lvgl_port lvgl nvs_flash driver esp_psram
)
