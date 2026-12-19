idf_component_register(
    SRCS "alarm.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_driver_ledc esp_driver_gpio esp_timer nvs_flash
)
