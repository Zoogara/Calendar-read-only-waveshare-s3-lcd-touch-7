/* The alarm and timer screens: setting them (one screen with two tabs, opened by tapping the time on the ambient
 * clock) and the ringing screen (any tap stops it; no snooze). The alarm and timer themselves - times, saving,
 * sound - are components/alarm.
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
static int s_hour, s_min;                     /* the alarm being edited */
static int s_th, s_tm = 5, s_ts;              /* the timer's length: kept, so the last one is offered again */
static bool s_timer_tab;
static lv_timer_t *s_count_timer;             /* refreshes the countdown while its tab is open */

static lv_obj_t *s_ring_text;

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

void ui_alarm_format_left(int seconds, char *out, size_t sz)
{
    if (seconds >= 3600) {
        snprintf(out, sz, "%d:%02d:%02d", seconds / 3600, seconds / 60 % 60, seconds % 60);
    } else {
        snprintf(out, sz, "%d:%02d", seconds / 60, seconds % 60);
    }
}

static void show_edit_time(void)
{
    char buf[16];
    if (!s_timer_tab) {
        format_time(s_hour, s_min, buf, sizeof(buf));
    } else {
        const int left = alarm_timer_remaining();
        const int v = left > 0 ? left : s_th * 3600 + s_tm * 60 + s_ts;
        snprintf(buf, sizeof(buf), "%d:%02d:%02d", v / 3600, v / 60 % 60, v % 60);
    }
    lv_label_set_text(s_time_label, buf);
    if (s_ampm_label != NULL) {
        lv_label_set_text(s_ampm_label, ui_get_cfg()->clock_24h ? "" : tfmt_ampm(false, s_hour));
    }
}

static void build_setting(void);

static void close_async(void *arg)
{
    (void)arg;
    ui_alarm_close();
    ui_screensaver_keypad_dismissed();   /* the closing tap isn't a new touch on the clock */
}

static void release_touch(void)
{
    lv_indev_t *indev = lv_indev_get_act();
    if (indev != NULL) {
        lv_indev_wait_release(indev);
    }
}

static void close_from_button(void)
{
    release_touch();
    lv_async_call(close_async, NULL);
}

/* What the + and - buttons change, and by how much. */
typedef enum { F_HOUR, F_MIN, F_TH, F_TM, F_TS } field_t;

static void step_cb(lv_event_t *e)
{
    const lv_event_code_t code = lv_event_get_code(e);
    if (code != LV_EVENT_SHORT_CLICKED && code != LV_EVENT_LONG_PRESSED_REPEAT) {
        return;
    }
    const int v = (int)(intptr_t)lv_event_get_user_data(e);      /* (field + 1), negated for "-" */
    const int d = v > 0 ? 1 : -1;
    switch ((field_t)(v * d - 1)) {
    case F_HOUR: s_hour = (s_hour + d + 24) % 24; break;
    case F_MIN:  s_min = (s_min + d + 60) % 60;   break;
    case F_TH:   s_th = (s_th + d + 24) % 24;     break;
    case F_TM:   s_tm = (s_tm + d + 60) % 60;     break;
    case F_TS:   s_ts = (s_ts + d + 60) % 60;     break;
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

static void start_cb(lv_event_t *e)
{
    (void)e;
    const int seconds = s_th * 3600 + s_tm * 60 + s_ts;
    if (seconds > 0) {                   /* nothing to start at 0:00:00 */
        alarm_timer_start(seconds);
        close_from_button();
    }
}

static void stop_timer_cb(lv_event_t *e)
{
    (void)e;
    alarm_timer_cancel();
    close_from_button();
}

/* The next tone, played once so it can be judged. */
static void tone_cb(lv_event_t *e)
{
    alarm_tone_set((alarm_tone_get() + 1) % alarm_tone_count());
    char text[24];
    snprintf(text, sizeof(text), "Tone: %s", alarm_tone_name(alarm_tone_get()));
    lv_label_set_text(lv_obj_get_child(lv_event_get_target(e), 0), text);
    redraw();
    alarm_sound_preview();
}

static void cancel_cb(lv_event_t *e)
{
    (void)e;
    close_from_button();
}

/* The tabs rebuild the screen; deferred, as the tapped button is one of the objects being deleted. */
static void rebuild_async(void *arg)
{
    if (s_set != NULL) {
        s_timer_tab = arg != NULL;
        build_setting();
    }
}

static void tab_cb(lv_event_t *e)
{
    release_touch();
    lv_async_call(rebuild_async, lv_event_get_user_data(e));
}

static void count_cb(lv_timer_t *t)
{
    (void)t;
    if (s_set != NULL && s_timer_tab && alarm_timer_remaining() > 0) {
        show_edit_time();
    }
}

static lv_obj_t *button(const char *text, int x, int y, int w, int h, uint32_t colour, lv_event_cb_t cb, void *user)
{
    lv_obj_t *b = lv_btn_create(s_set);
    lv_obj_set_size(b, w, h);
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

static void plus_minus(int x, field_t f)
{
    button("+", x, -125, 130, 64, 0x333333, step_cb, (void *)(intptr_t)(f + 1));
    button("-", x, 95, 130, 64, 0x333333, step_cb, (void *)(intptr_t)-(int)(f + 1));
}

/* (Re)fills the setting screen for the current tab. */
static void build_setting(void)
{
    lv_obj_clean(s_set);
    s_ampm_label = NULL;
    int h, m;
    const bool alarm_on = alarm_get(&h, &m);
    const bool running = alarm_timer_remaining() > 0;

    button(alarm_on ? "Alarm (on)" : "Alarm", -105, -205, 200, 48, s_timer_tab ? 0x222222 : 0x1F5F99, tab_cb, NULL);
    button(running ? "Timer (running)" : "Timer", 105, -205, 200, 48, s_timer_tab ? 0x1F5F99 : 0x222222, tab_cb,
           (void *)(intptr_t)1);

    char tone[24];
    snprintf(tone, sizeof(tone), "Tone: %s", alarm_tone_name(alarm_tone_get()));
    button(tone, 307, -205, 170, 48, 0x333333, tone_cb, NULL);

    s_time_label = label(s_set, &gcal_font_clock_md, "", 0, -15);
    button("Cancel", -250, 190, 200, 64, 0x333333, cancel_cb, NULL);
    if (!s_timer_tab) {
        s_ampm_label = label(s_set, &gcal_font_20, "", 250, -15);
        plus_minus(-110, F_HOUR);
        plus_minus(110, F_MIN);
        button("Alarm off", 0, 190, 200, 64, 0x6B2A2A, off_cb, NULL);
        button("Set alarm", 250, 190, 200, 64, 0x1F5F99, set_cb, NULL);
    } else if (running) {
        button("Stop timer", 250, 190, 200, 64, 0x6B2A2A, stop_timer_cb, NULL);
    } else {
        plus_minus(-160, F_TH);
        plus_minus(0, F_TM);
        plus_minus(160, F_TS);
        label(s_set, &gcal_font_14, "hours", -160, 143);
        label(s_set, &gcal_font_14, "minutes", 0, 143);
        label(s_set, &gcal_font_14, "seconds", 160, 143);
        button("Start", 250, 190, 200, 64, 0x1F5F99, start_cb, NULL);
    }
    show_edit_time();
    redraw();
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
    alarm_get(&s_hour, &s_min);
    s_timer_tab = alarm_timer_remaining() > 0;     /* a running countdown is what's most likely wanted */
    s_set = full_screen();
    s_count_timer = lv_timer_create(count_cb, 250, NULL);
    build_setting();
}

void ui_alarm_close(void)
{
    if (s_set == NULL) {
        return;
    }
    if (s_count_timer != NULL) {
        lv_timer_del(s_count_timer);
        s_count_timer = NULL;
    }
    alarm_sound_stop();                  /* a tone being tried out */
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
    s_ring_text = label(s_ring, &gcal_font_20, "", 0, 110);
    lv_obj_add_event_cb(s_ring, ring_pressed_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_flag(s_ring, LV_OBJ_FLAG_HIDDEN);
}

void ui_alarm_ring(bool timer)
{
    if (s_ring == NULL) {
        return;
    }
    ui_alarm_close();
    int hour, minute;
    alarm_get(&hour, &minute);
    char buf[12];
    if (timer) {
        snprintf(buf, sizeof(buf), "0:00");
    } else {
        format_time(hour, minute, buf, sizeof(buf));
    }
    lv_label_set_text(s_ring_time, buf);
    lv_label_set_text(s_ring_text, timer ? "Timer - tap the screen to stop" : "Alarm - tap the screen to stop");
    lv_obj_align(s_ring_time, LV_ALIGN_CENTER, 0, -40);
    lv_obj_align(s_ring_text, LV_ALIGN_CENTER, 0, 110);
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
