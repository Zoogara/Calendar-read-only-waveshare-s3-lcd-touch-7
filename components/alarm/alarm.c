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
#define TICK_US        (10 * 1000)
#define DUTY_PREVIEW   192               /* of 1024; 512 (a square wave) is as loud as this output gets */
#define DUTY_SOFT      48                /* the alarm starts here... */
#define DUTY_LOUD      448               /* ...and reaches this after RAMP_TICKS */
#define RAMP_TICKS     (30 * 100)

/* One note: sweeps from hz to end_hz (equal for a steady note) over ms. A struck note dies away like a bell's;
 * hz 0 is a rest. */
typedef struct {
    uint16_t hz, end_hz, ms;
    bool struck;
} note_t;

#define BELL(f, t)  { (f), (f), (t), true }
#define BEEP(f, t)  { (f), (f), (t), false }
#define GLIDE(a, b, t)  { (a), (b), (t), true }
#define REST(t)     { 0, 0, (t), false }

static const note_t s_chime[] = { BELL(784, 450), BELL(659, 450), BELL(523, 900), REST(900) };
static const note_t s_bells[] = {   /* the Westminster quarter */
    BELL(831, 420), BELL(740, 420), BELL(659, 420), BELL(494, 800), REST(250),
    BELL(659, 420), BELL(831, 420), BELL(740, 420), BELL(494, 900), REST(1200),
};
static const note_t s_marimba[] = {
    BELL(523, 150), BELL(659, 150), BELL(784, 150), BELL(1047, 260), BELL(784, 150), BELL(1047, 150),
    BELL(1319, 500), REST(700),
};
static const note_t s_beeps[] = {
    BEEP(2048, 80), REST(70), BEEP(2048, 80), REST(70), BEEP(2048, 80), REST(70), BEEP(2048, 80), REST(550),
};
static const note_t s_birds[] = {
    GLIDE(2200, 3400, 90), REST(40), GLIDE(2400, 3600, 90), REST(180), GLIDE(3500, 2300, 140), REST(350),
    GLIDE(2600, 3300, 60), GLIDE(2600, 3300, 60), GLIDE(2600, 3300, 60), REST(900),
};

#define TONE(name, n)  { (name), (n), sizeof(n) / sizeof((n)[0]) }
static const struct {
    const char *name;
    const note_t *notes;
    size_t count;
} s_tones[] = {
    TONE("Chime", s_chime), TONE("Bells", s_bells), TONE("Marimba", s_marimba),
    TONE("Beeps", s_beeps), TONE("Birds", s_birds),
};
#define TONE_COUNT ((int)(sizeof(s_tones) / sizeof(s_tones[0])))

/* NVS: one 32-bit value, bit 16 = on, low 16 bits = minutes after midnight. */
#define NVS_NS  "alarm"
#define NVS_KEY "alarm"
#define NVS_KEY_TONE "tone"
#define ON_BIT  (1u << 16)

static volatile uint32_t s_value = 7 * 60;   /* off, 07:00 */
static volatile uint8_t s_tone;
static volatile bool s_sounding, s_restart, s_once;
static esp_timer_handle_t s_timer;
static long s_fired = -1;                    /* the minute it last rang (or was set) in */
static int64_t s_timer_end_us;               /* 0 = no countdown running */

static void set_duty(uint32_t duty)
{
    ledc_set_duty(SOUND_MODE, SOUND_CHANNEL, duty);
    ledc_update_duty(SOUND_MODE, SOUND_CHANNEL);
}

/* Runs in the esp_timer task while something is sounding; stops its own timer once asked to. */
static void tick_cb(void *arg)
{
    static size_t index;
    static uint32_t tick, total_ticks;
    if (s_restart) {
        s_restart = false;
        index = 0;
        tick = total_ticks = 0;
    }
    const size_t count = s_tones[s_tone].count;
    if (s_once && index >= count) {
        s_sounding = false;
    }
    if (!s_sounding) {
        set_duty(0);
        esp_timer_stop(s_timer);
        return;
    }
    const note_t *n = &s_tones[s_tone].notes[index % count];
    const uint32_t len = n->ms / (TICK_US / 1000);

    if (n->hz == 0) {
        set_duty(0);
    } else {
        if (tick == 0 || n->hz != n->end_hz) {
            ledc_set_freq(SOUND_MODE, SOUND_TIMER, n->hz + ((int)n->end_hz - (int)n->hz) * (int)tick / (int)len);
        }
        uint32_t duty = DUTY_PREVIEW;
        if (!s_once) {
            const uint32_t ramp = total_ticks < RAMP_TICKS ? total_ticks : RAMP_TICKS;
            duty = DUTY_SOFT + (DUTY_LOUD - DUTY_SOFT) * ramp / RAMP_TICKS;
        }
        if (n->struck) {                 /* dies away, faster at first */
            const uint32_t left = len - tick;
            duty = duty * left / len * left / len;
        }
        set_duty(duty);
    }

    total_ticks++;
    if (++tick >= len) {
        tick = 0;
        index++;
    }
}

static void sound(bool once)
{
    if (s_timer == NULL) {
        return;
    }
    s_once = once;
    s_restart = true;
    s_sounding = true;
    esp_timer_start_periodic(s_timer, TICK_US);   /* "already running" is fine */
}

void alarm_sound_start(void)
{
    sound(false);
}

void alarm_sound_preview(void)
{
    sound(true);
}

void alarm_sound_stop(void)
{
    s_sounding = false;
}

int alarm_tone_count(void)
{
    return TONE_COUNT;
}

int alarm_tone_get(void)
{
    return s_tone;
}

const char *alarm_tone_name(int tone)
{
    return tone >= 0 && tone < TONE_COUNT ? s_tones[tone].name : "";
}

void alarm_init(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        uint32_t v;
        if (nvs_get_u32(h, NVS_KEY, &v) == ESP_OK && (v & 0xFFFF) < 24 * 60) {
            s_value = v;
        }
        uint8_t tone;
        if (nvs_get_u8(h, NVS_KEY_TONE, &tone) == ESP_OK && tone < TONE_COUNT) {
            s_tone = tone;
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
    const esp_timer_create_args_t args = { .callback = tick_cb, .name = "alarm_sound" };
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
            err = nvs_set_u8(h, NVS_KEY_TONE, s_tone);
        }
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

static void save(void)
{
    if (xTaskCreate(save_task, "alarm_save", 3072, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "not saved: no memory for the save task");
    }
}

void alarm_tone_set(int tone)
{
    if (tone >= 0 && tone < TONE_COUNT) {
        s_tone = (uint8_t)tone;
        save();
    }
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

    save();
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

void alarm_timer_start(int seconds)
{
    s_timer_end_us = seconds > 0 ? esp_timer_get_time() + (int64_t)seconds * 1000000 : 0;
    ESP_LOGI(TAG, "timer started, %d s", seconds);
}

void alarm_timer_cancel(void)
{
    s_timer_end_us = 0;
}

int alarm_timer_remaining(void)
{
    if (s_timer_end_us == 0) {
        return 0;
    }
    const int64_t left = s_timer_end_us - esp_timer_get_time();
    return left > 0 ? (int)((left + 999999) / 1000000) : 1;   /* stays "running" until alarm_timer_due() has seen it */
}

bool alarm_timer_due(void)
{
    if (s_timer_end_us == 0 || esp_timer_get_time() < s_timer_end_us) {
        return false;
    }
    s_timer_end_us = 0;
    return true;
}
