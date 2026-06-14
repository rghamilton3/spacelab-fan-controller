idf_component_register(
    SRCS "fan_pwm.c"
    INCLUDE_DIRS "."
    REQUIRES esp_driver_ledc
)
