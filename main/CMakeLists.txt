idf_component_register(
    SRCS "app_main.cpp"
    INCLUDE_DIRS "."
    REQUIRES board display lvgl_port i2c_bus tmp117 fan_tach fan_pwm fan_curve encoder ui telemetry nas_input net_api nvs_flash driver esp_psram esp_timer
)
