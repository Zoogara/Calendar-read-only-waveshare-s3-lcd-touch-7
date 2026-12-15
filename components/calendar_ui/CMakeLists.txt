idf_component_register(
    SRCS "calendar_ui.c" "ui_time.c" "ui_month.c" "ui_week.c" "ui_day.c" "ui_upnext.c" "ui_screensaver.c" "ui_clock.c" "ui_clock_wx.c" "gcal_font_clock_md.c" "gcal_font_temp.c" "gcal_font_18.c" "ui_reminder.c" "ui_settings_dialog.c" "ui_lock.c" "ui_weather.c" "ui_detail.c" "ui_link.c" "ui_history.c" "ui_feed.c" "gcal_font_14.c" "gcal_font_20.c" "gcal_font_clock.c" "gcal_font_icon_clock.c" "gcal_font_icon_bell.c" "gcal_font_weather.c" "gcal_font_weather_48.c" "gcal_font_weather_24.c" "gcal_font_ampm.c" "time_fmt.c"
    INCLUDE_DIRS "include"
    REQUIRES readlater lvgl app_common gcal board_bsp esp_app_format esp_timer heap provisioning ota_update presence_sensor light_sensor weather onthisday rss_feed
)
