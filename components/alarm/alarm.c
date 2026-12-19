#include "alarm.h"

#include <stdint.h>
#include <time.h>

#include "driver/ledc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"

static const char *TAG = "alarm";

#define SOUND_GPIO     43
#define SOUND_MODE     LEDC_LOW_SPEED_MODE
#define SOUND_TIMER    LEDC_TIMER_1      /* timer 0 / channel 0 drive the backlight */
#define SOUND_CHANNEL  LEDC_CHANNEL_1
#define SOUND_DUTY     128               /* of 1024 */
#define STEP_US        (180 * 1000)

/* C5 E5 G5 C6, then a pause (0 = silent). */
static const uint16_t s_pattern_hz[] = { 523, 659, 784, 1047, 0, 0, 0 };
#define STEP_COUNT (sizeof(s_pattern_hz) / sizeof(s_pattern_hz[0]))

/* NVS: one 32-bit value, bit 16 = on, low 16 bits = minutes after midnight. */
#define NVS_NS  "alarm"
#define NVS_KEY "alarm"
#define ON_BIT  (1u << 16)

static volatile uint32_t s_value = 7 * 60;   /* off, 07:00 */
static volatile bool s_sounding;
static esp_timer_handle_t s_timer;
static size_t s_step;
static long s_fired = -1;                    /* the minute it last rang (or was set) in */

static void set_duty(uint32_t duty)
{
    ledc_set_duty(SOUND_MODE, SOUND_CHANNEL, duty);
    ledc_update_duty(SOUND_MODE, SOUND_CHANNEL);
}

/* Runs in the esp_timer task while the alarm sounds; stops its own timer once asked to. */
static void step_cb(void *arg)
{
    if (!s_sounding) {
        set_duty(0);
        esp_timer_stop(s_timer);
        return;
    }
    const uint16_t hz = s_pattern_hz[s_step];
    s_step = (s_step + 1) % STEP_COUNT;
    if (hz != 0) {
        ledc_set_freq(SOUND_MODE, SOUND_TIMER, hz);
        set_duty(SOUND_DUTY);
    } else {
        set_duty(0);
    }
}

void alarm_sound_start(void)
{
    if (s_timer == NULL) {
        return;
    }
    s_step = 0;
    s_sounding = true;
    esp_timer_start_periodic(s_timer, STEP_US);   /* "already running" is fine */
}

void alarm_sound_stop(void)
{
    s_sounding = false;
}

void alarm_init(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        uint32_t v;
        if (nvs_get_u32(h, NVS_KEY, &v) == ESP_OK && (v & 0xFFFF) < 24 * 60) {
            s_value = v;
        }
        nvs_close(h);
    }

    const ledc_timer_config_t timer_cfg = {
        .speed_mode = SOUND_MODE,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num = SOUND_TIMER,
        .freq_hz = 523,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    const ledc_channel_config_t ch_cfg = {
        .gpio_num = SOUND_GPIO,      /* this also detaches the serial console's output from the pin */
        .speed_mode = SOUND_MODE,
        .channel = SOUND_CHANNEL,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = SOUND_TIMER,
        .duty = 0,
        .hpoint = 0,
    };
    const esp_timer_create_args_t args = { .callback = step_cb, .name = "alarm_sound" };
    if (ledc_timer_config(&timer_cfg) != ESP_OK || ledc_channel_config(&ch_cfg) != ESP_OK ||
        esp_timer_create(&args, &s_timer) != ESP_OK) {
        ESP_LOGE(TAG, "sound setup failed");
        s_timer = NULL;
    }
}

bool alarm_get(int *hour, int *minute)
{
    const uint32_t v = s_value;
    *hour = (int)(v & 0xFFFF) / 60;
    *minute = (int)(v & 0xFFFF) % 60;
    return (v & ON_BIT) != 0;
}

/* A flash write needs an internal-RAM stack, which the LVGL task does not have. */
static void save_task(void *arg)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_u32(h, NVS_KEY, s_value);
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "not saved: %s", esp_err_to_name(err));
    }
    vTaskDelete(NULL);
}

static long minute_key(const struct tm *t)
{
    return (long)t->tm_yday * 24 * 60 + t->tm_hour * 60 + t->tm_min;
}

void alarm_set(bool on, int hour, int minute)
{
    s_value = (uint32_t)(hour * 60 + minute) | (on ? ON_BIT : 0);

    /* Setting it to the current minute must not ring straight away. */
    time_t now = time(NULL);
    struct tm t;
    localtime_r(&now, &t);
    s_fired = minute_key(&t);

    if (xTaskCreate(save_task, "alarm_save", 3072, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "not saved: no memory for the save task");
    }
    ESP_LOGI(TAG, "%s, %02d:%02d", on ? "on" : "off", hour, minute);
}

bool alarm_due(void)
{
    int hour, minute;
    if (!alarm_get(&hour, &minute)) {
        return false;
    }
    time_t now = time(NULL);
    struct tm t;
    localtime_r(&now, &t);
    if (t.tm_year < 120 || t.tm_hour != hour || t.tm_min != minute || minute_key(&t) == s_fired) {
        return false;    /* (before 2020 = the time hasn't been fetched yet) */
    }
    s_fired = minute_key(&t);
    return true;
}
