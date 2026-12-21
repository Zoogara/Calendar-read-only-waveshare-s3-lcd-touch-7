/* Stand-ins for the hardware and network modules the UI code calls. */
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "lvgl.h"
#include "demo.h"

time_t host_time(time_t *t)
{
    time_t n = demo_now();
    if (t != NULL) {
        *t = n;
    }
    return n;
}

bool bsp_lvgl_lock(uint32_t timeout_ms) { (void)timeout_ms; return true; }
void bsp_lvgl_unlock(void) {}
esp_err_t bsp_display_set_brightness_permille(uint16_t p) { (void)p; return ESP_OK; }
esp_err_t bsp_display_fade_brightness_permille(uint16_t p, uint32_t ms) { (void)p; (void)ms; return ESP_OK; }
esp_err_t bsp_display_backlight(bool on) { (void)on; return ESP_OK; }
void *bsp_get_i2c_bus(void) { return 0; }

esp_err_t light_sensor_init(void *bus) { (void)bus; return ESP_FAIL; }
esp_err_t light_sensor_read_lux(float *lux) { (void)lux; return ESP_FAIL; }
bool presence_sensor_is_detected(void) { return true; }
void ui_settings_dialog_show(void) {}
void ui_settings_toggle_clock_face(void) {}

/* calendar_ui.c asks this when the Update item is tapped; the renderer never gets there. */
bool ota_update_url_is_insecure(const char *url) { return url && strncmp(url, "https://", 8) != 0; }

/* The link card's Save button: the renderer has no flash and no clock to save against. */
#include "readlater.h"
rl_add_result_t readlater_add(const char *title, const char *url, uint16_t keep_days)
{
    (void)title; (void)url; (void)keep_days;
    return RL_ADDED;
}

/* The settings menu lists the connection; fictional values. */
#include <stdio.h>
#include "wifi_sta.h"
bool wifi_sta_get_status(wifi_sta_status_t *out)
{
    out->connected = true;
    snprintf(out->ip, sizeof(out->ip), "192.168.1.23");
    snprintf(out->ssid, sizeof(out->ssid), "HomeNet");
    out->rssi = -52;
    return true;
}

/* The alarm (components/alarm) is hardware and flash: off, and silent, in the renderer. */
#include "alarm.h"
bool alarm_get(int *hour, int *minute) { *hour = 7; *minute = 0; return false; }
void alarm_set(bool on, int hour, int minute) { (void)on; (void)hour; (void)minute; }
void alarm_sound_start(void) {}
void alarm_sound_stop(void) {}
bool alarm_due(void) { return false; }
static int s_timer_left;
void alarm_timer_start(int seconds) { s_timer_left = seconds; }
void alarm_timer_cancel(void) { s_timer_left = 0; }
int alarm_timer_remaining(void) { return s_timer_left; }
bool alarm_timer_due(void) { return false; }
int alarm_tone_count(void) { return 5; }
int alarm_tone_get(void) { return 0; }
const char *alarm_tone_name(int tone) { (void)tone; return "Marimba"; }
void alarm_tone_set(int tone) { (void)tone; }
void alarm_sound_preview(void) {}
