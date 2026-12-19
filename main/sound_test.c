/* Temporary hardware test for the speaker amplifier on GPIO43 (the TXD pin of the UART2 connector,
 * with switch SW1 on UART2). Taking the pin detaches the UART0 console's output from it.
 * Plays four rising notes shortly after boot and then every 15 seconds. */
#include "sound_test.h"

#include "driver/ledc.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "sound_test";

#define SOUND_GPIO     43
#define SOUND_MODE     LEDC_LOW_SPEED_MODE
#define SOUND_TIMER    LEDC_TIMER_1      /* timer 0 / channel 0 drive the backlight */
#define SOUND_CHANNEL  LEDC_CHANNEL_1
#define SOUND_DUTY     128               /* of 1024: 12.5 %, quieter than a full square wave */
#define NOTE_US        (180 * 1000)
#define PERIOD_US      (15 * 1000 * 1000)

static const uint32_t s_notes_hz[] = { 523, 659, 784, 1047 }; /* C5 E5 G5 C6 */
#define NOTE_COUNT (sizeof(s_notes_hz) / sizeof(s_notes_hz[0]))

static esp_timer_handle_t s_note_timer;
static size_t s_note;

static void set_duty(uint32_t duty)
{
    ledc_set_duty(SOUND_MODE, SOUND_CHANNEL, duty);
    ledc_update_duty(SOUND_MODE, SOUND_CHANNEL);
}

/* Runs in the esp_timer task: starts the next note, or goes silent after the last one. */
static void note_cb(void *arg)
{
    if (s_note >= NOTE_COUNT) {
        set_duty(0);
        return;
    }
    ledc_set_freq(SOUND_MODE, SOUND_TIMER, s_notes_hz[s_note++]);
    set_duty(SOUND_DUTY);
    esp_timer_start_once(s_note_timer, NOTE_US);
}

static void sequence_cb(void *arg)
{
    ESP_LOGI(TAG, "playing");
    s_note = 0;
    note_cb(NULL);
}

void sound_test_start(void)
{
    const ledc_timer_config_t timer_cfg = {
        .speed_mode = SOUND_MODE,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num = SOUND_TIMER,
        .freq_hz = 523,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    const ledc_channel_config_t ch_cfg = {
        .gpio_num = SOUND_GPIO,
        .speed_mode = SOUND_MODE,
        .channel = SOUND_CHANNEL,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = SOUND_TIMER,
        .duty = 0,
        .hpoint = 0,
    };
    const esp_timer_create_args_t note_args = { .callback = note_cb, .name = "sound_note" };
    const esp_timer_create_args_t seq_args = { .callback = sequence_cb, .name = "sound_seq" };
    esp_timer_handle_t seq_timer;

    if (ledc_timer_config(&timer_cfg) != ESP_OK || ledc_channel_config(&ch_cfg) != ESP_OK ||
        esp_timer_create(&note_args, &s_note_timer) != ESP_OK ||
        esp_timer_create(&seq_args, &seq_timer) != ESP_OK ||
        esp_timer_start_periodic(seq_timer, PERIOD_US) != ESP_OK) {
        ESP_LOGE(TAG, "setup failed");
        return;
    }
    ESP_LOGI(TAG, "tone on GPIO%d every 15 s", SOUND_GPIO);
}
