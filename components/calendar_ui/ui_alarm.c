/* The alarm screens: setting it (opened by tapping the time on the ambient clock) and the ringing screen
 * (any tap stops it; no snooze). The alarm itself - time, saving, sound - is components/alarm.
 *
 * The ringing screen is built once at startup so that nothing has to be allocated when the alarm goes off.
 * The setting screen is built when opened and deleted when closed. */
#include <stdio.h>
#include <time.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

#include "alarm.h"
#include "calendar_ui_internal.h"
#include "time_fmt.h"
#include "ui_theme.h"

static const char *TAG = "ui_alarm";

#define MIN_FREE_BLOCK  4096                  /* don't open the setting screen with less than this */
#define RING_MAX_MS     (10U * 60U * 1000U)   /* give up if nobody taps */

static lv_obj_t *s_set;                       /* the setting screen, NULL when closed */
static lv_obj_t *s_time_label, *s_ampm_label;
static int s_hour, s_min;

static lv_obj_t *s_ring, *s_ring_time;
static bool s_ringing;
static uint32_t s_ring_start_ms;

static void redraw(void)
{
    lv_obj_invalidate(lv_scr_act());
    lv_refr_now(NULL);
    lv_obj_invalidate(lv_scr_act());
    lv_refr_now(NULL);
}

static void format_time(int hour, int minute, char *out, size_t sz)
{
    char h[4];
    tfmt_clock_hour(ui_get_cfg()->clock_24h, hour, h, sizeof(h));
    snprintf(out, sz, "%s:%02d", h, minute);
}

static lv_obj_t *full_screen(void)
{
    lv_obj_t *o = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(o, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, const char *text, int x, int y)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, ui_color(UI_COLOR_TEXT_MUTED), 0);
    lv_label_set_text(l, text);
    lv_obj_align(l, LV_ALIGN_CENTER, x, y);
    return l;
}

/* ---- setting screen ---- */

static void show_edit_time(void)
{
    char buf[12];
    format_time(s_hour, s_min, buf, sizeof(buf));
    lv_label_set_text(s_time_label, buf);
    lv_label_set_text(s_ampm_label, ui_get_cfg()->clock_24h ? "" : tfmt_ampm(false, s_hour));
}

static void close_async(void *arg)
{
    (void)arg;
    ui_alarm_close();
    ui_screensaver_keypad_dismissed();   /* the closing tap isn't a new touch on the clock */
}

static void close_from_button(void)
{
    lv_indev_t *indev = lv_indev_get_act();
    if (indev != NULL) {
        lv_indev_wait_release(indev);
    }
    lv_async_call(close_async, NULL);
}

static void step_cb(lv_event_t *e)
{
    const lv_event_code_t code = lv_event_get_code(e);
    if (code != LV_EVENT_SHORT_CLICKED && code != LV_EVENT_LONG_PRESSED_REPEAT) {
        return;
    }
    const int step = (int)(intptr_t)lv_event_get_user_data(e);   /* minutes: +-60 or +-1 */
    if (step >= 60 || step <= -60) {
        s_hour = (s_hour + step / 60 + 24) % 24;
    } else {
        s_min = (s_min + step + 60) % 60;
    }
    show_edit_time();
    redraw();
}

static void set_cb(lv_event_t *e)
{
    (void)e;
    alarm_set(true, s_hour, s_min);
    close_from_button();
}

static void off_cb(lv_event_t *e)
{
    (void)e;
    alarm_set(false, s_hour, s_min);
    close_from_button();
}

static void cancel_cb(lv_event_t *e)
{
    (void)e;
    close_from_button();
}

static lv_obj_t *button(const char *text, int x, int y, int w, uint32_t colour, lv_event_cb_t cb, void *user)
{
    lv_obj_t *b = lv_btn_create(s_set);
    lv_obj_set_size(b, w, 64);
    lv_obj_align(b, LV_ALIGN_CENTER, x, y);
    lv_obj_set_style_bg_color(b, lv_color_hex(colour), 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_add_event_cb(b, cb, cb == step_cb ? LV_EVENT_ALL : LV_EVENT_CLICKED, user);
    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, &gcal_font_20, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0xFFFFFF), 0);
    lv_label_set_text(l, text);
    lv_obj_center(l);
    return b;
}

void ui_alarm_open(void)
{
    if (s_set != NULL || s_ringing) {
        return;
    }
    if (heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) < MIN_FREE_BLOCK) {
        ESP_LOGW(TAG, "not opening: low internal memory");
        return;
    }
    const bool on = alarm_get(&s_hour, &s_min);
    s_set = full_screen();
    label(s_set, &gcal_font_20, on ? "Alarm is on" : "Alarm is off", 0, -205);
    s_time_label = label(s_set, &gcal_font_clock_md, "", 0, -20);
    s_ampm_label = label(s_set, &gcal_font_20, "", 250, -20);

    button("+", -110, -140, 130, 0x333333, step_cb, (void *)(intptr_t)60);
    button("+", 110, -140, 130, 0x333333, step_cb, (void *)(intptr_t)1);
    button("-", -110, 100, 130, 0x333333, step_cb, (void *)(intptr_t)-60);
    button("-", 110, 100, 130, 0x333333, step_cb, (void *)(intptr_t)-1);

    button("Cancel", -250, 190, 200, 0x333333, cancel_cb, NULL);
    button("Alarm off", 0, 190, 200, 0x6B2A2A, off_cb, NULL);
    button("Set alarm", 250, 190, 200, 0x1F5F99, set_cb, NULL);
    show_edit_time();
    redraw();
}

void ui_alarm_close(void)
{
    if (s_set == NULL) {
        return;
    }
    lv_obj_del(s_set);
    s_set = NULL;
    redraw();
}

bool ui_alarm_is_open(void)
{
    return s_set != NULL;
}

/* ---- ringing screen ---- */

static void stop_async(void *arg)
{
    (void)arg;
    ui_alarm_stop();
    ui_screensaver_keypad_dismissed();
}

static void ring_pressed_cb(lv_event_t *e)
{
    (void)e;
    alarm_sound_stop();                       /* silent at once */
    lv_indev_t *indev = lv_indev_get_act();
    if (indev != NULL) {
        lv_indev_wait_release(indev);         /* the tap must not reach what is underneath */
    }
    lv_async_call(stop_async, NULL);
}

void ui_alarm_init(void)
{
    s_ring = full_screen();
    s_ring_time = label(s_ring, &gcal_font_clock_md, "", 0, -40);
    label(s_ring, &gcal_font_20, "Alarm - tap the screen to stop", 0, 110);
    lv_obj_add_event_cb(s_ring, ring_pressed_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_flag(s_ring, LV_OBJ_FLAG_HIDDEN);
}

void ui_alarm_ring(void)
{
    if (s_ring == NULL) {
        return;
    }
    ui_alarm_close();
    int hour, minute;
    alarm_get(&hour, &minute);
    char buf[12];
    format_time(hour, minute, buf, sizeof(buf));
    lv_label_set_text(s_ring_time, buf);
    lv_obj_move_foreground(s_ring);
    lv_obj_clear_flag(s_ring, LV_OBJ_FLAG_HIDDEN);
    s_ringing = true;
    s_ring_start_ms = lv_tick_get();
    redraw();
    alarm_sound_start();
    ESP_LOGI(TAG, "ringing");
}

void ui_alarm_stop(void)
{
    if (!s_ringing) {
        return;
    }
    alarm_sound_stop();
    s_ringing = false;
    lv_obj_add_flag(s_ring, LV_OBJ_FLAG_HIDDEN);
    redraw();
    ESP_LOGI(TAG, "stopped");
}

bool ui_alarm_ringing(void)
{
    if (s_ringing && lv_tick_get() - s_ring_start_ms >= RING_MAX_MS) {
        ui_alarm_stop();
    }
    return s_ringing;
}
