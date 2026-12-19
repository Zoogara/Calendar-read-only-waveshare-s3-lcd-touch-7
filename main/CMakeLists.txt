idf_component_register(
    SRCS "main.c" "sound_test.c"
    INCLUDE_DIRS "."
    REQUIRES esp_driver_ledc esp_timer readlater app_common provisioning gcal calendar_ui board_bsp sd_card presence_sensor remote_log rss_feed ota_update ha_weather onthisday json nvs_flash esp_netif lwip
)
