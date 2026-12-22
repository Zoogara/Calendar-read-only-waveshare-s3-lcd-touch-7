/* BOM weather warnings screen - opened by tapping the warning icon on the "clock and weather" face (ui_clock_wx.c).
 *
 * Built like the weather panel (ui_weather.c): a full-screen scrolling overlay on lv_layer_top(), made when opened and
 * deleted when closed; a tap closes it (a drag scrolls) and ui_screensaver.c closes it after a minute untouched. The
 * clock face behind it is given back while it is open, as for the weather panel, to spare internal RAM.
 *
 * Every bulletin the sensor still lists is shown, the ones in force first. CANCELLATIONS are shown for what they are
 * (see components/ha_weather/ha_warn_calc.h): a bulletin that only cancels, or that cancels the warning for the
 * configured district, is in the second group, dimmed, headed "Cancelled"; a bulletin that carries on in some areas and
 * is cancelled in others says which are which. Nothing here relies on the bulletin's overall phase. */
#include "calendar_ui_internal.h"
#include "ui_theme.h"
#include "ha_weather.h"
#include "time_fmt.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include "esp_log.h"
#include "esp_heap_caps.h"

#define BG_COLOR     0x000000
#define HEAD_COLOR   0xE8EAED
#define TEXT_COLOR   0xBDC1C6
#define DIM_COLOR    0x80868B
#define AMBER        0xF9AB00
#define RED          0xFF3B30
#define GREEN        0x81C995

static const char *TAG = "ui_warnings";

static lv_obj_t *s_overlay;
static lv_obj_t *s_time_label;
static lv_timer_t *s_time_timer;

static void delete_overlay(void)
{
    if (s_overlay == NULL) {
        return;
    }
    if (s_time_timer != NULL) {
        lv_timer_del(s_time_timer);
        s_time_timer = NULL;
    }
    lv_obj_del(s_overlay);
    s_overlay = NULL;
    s_time_label = NULL;
    ui_clock_wx_resume();
    /* See ui_weather.c: a full-screen lv_layer_top() object needs both framebuffers redrawn after it goes. */
    lv_obj_invalidate(lv_scr_act());
    lv_refr_now(NULL);
    lv_obj_invalidate(lv_scr_act());
    lv_refr_now(NULL);
}

static void close_async(void *arg)
{
    (void)arg;
    delete_overlay();
    ui_screensaver_keypad_dismissed();   /* the closing tap isn't a new touch on the clock */
    ESP_LOGI(TAG, "closed");
}

static void time_tick_cb(lv_timer_t *t)
{
    (void)t;
    if (s_time_label == NULL) {
        return;
    }
    time_t now = time(NULL);
    struct tm lt;
    localtime_r(&now, &lt);
    char buf[16];
    tfmt_hm(ui_get_cfg()->clock_24h, lt.tm_hour, lt.tm_min, buf, sizeof(buf));
    if (strcmp(lv_label_get_text(s_time_label), buf) != 0) {
        lv_label_set_text(s_time_label, buf);
    }
}

static void tap_cb(lv_event_t *e)
{
    (void)e;
    lv_indev_t *indev = lv_indev_get_act();
    if (indev != NULL) {
        lv_indev_wait_release(indev);
    }
    lv_async_call(close_async, NULL);
}

static lv_obj_t *add_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, text);
    lv_obj_add_flag(l, LV_OBJ_FLAG_EVENT_BUBBLE);
    return l;
}

static lv_obj_t *add_wrapping(lv_obj_t *parent, uint32_t color, const char *text)
{
    lv_obj_t *l = add_label(parent, &gcal_font_20, color, text);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    return l;
}

static void add_gap(lv_obj_t *list, int h)
{
    lv_obj_t *g = lv_obj_create(list);
    lv_obj_remove_style_all(g);
    lv_obj_set_size(g, LV_PCT(100), h);
    lv_obj_clear_flag(g, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g, LV_OBJ_FLAG_EVENT_BUBBLE);
}

/* "Wed 23 Dec, 8:35 pm" in the display's time style. */
static void when_text(time_t t, char *out, size_t sz)
{
    struct tm lt;
    localtime_r(&t, &lt);
    char day[24], hm[16];
    strftime(day, sizeof(day), "%a %d %b", &lt);
    tfmt_hm(ui_get_cfg()->clock_24h, lt.tm_hour, lt.tm_min, hm, sizeof(hm));
    snprintf(out, sz, "%s, %s", day, hm);
}

/* One bulletin. in_force = false draws it dimmed, as a cancellation. */
static void add_bulletin(lv_obj_t *list, const ha_warning_t *w, bool in_force)
{
    const bool urgent = strcmp(w->type, "tropical_cyclone_warning") == 0 || strcmp(w->type, "tsunami_warning") == 0;
    const uint32_t head = in_force ? (urgent ? RED : AMBER) : DIM_COLOR;
    const uint32_t text = in_force ? TEXT_COLOR : DIM_COLOR;
    char buf[200];

    /* Title, and when it runs out. */
    const char *title = w->title[0] ? w->title : (w->type[0] ? w->type : "Warning");
    if (w->expires > 0 && in_force) {
        char when[48];
        when_text(w->expires, when, sizeof(when));
        snprintf(buf, sizeof(buf), "%s   (until %s)", title, when);
    } else if (!in_force) {
        snprintf(buf, sizeof(buf), "%s - cancelled", title);
    } else {
        snprintf(buf, sizeof(buf), "%s", title);
    }
    add_wrapping(list, head, buf);

    /* The areas: which are still in force and which are cancelled. */
    char *in = heap_caps_malloc(2 * 760, MALLOC_CAP_SPIRAM);
    char *can = in != NULL ? in + 760 : NULL;
    if (in != NULL) {
        ha_warn_split(w->details, in, 760, can, 760);
        if (in_force && in[0] != '\0' && can[0] != '\0') {
            add_wrapping(list, GREEN, "Still in force:");
            add_wrapping(list, TEXT_COLOR, in);
            add_wrapping(list, DIM_COLOR, "Cancelled:");
            add_wrapping(list, DIM_COLOR, can);
        } else if (in_force && in[0] != '\0') {
            add_wrapping(list, TEXT_COLOR, in);
        } else if (can[0] != '\0') {
            /* A cancellation. For a district that is cancelled while the warning continues elsewhere, say so. */
            add_wrapping(list, DIM_COLOR, can);
            if (in[0] != '\0') {
                add_wrapping(list, DIM_COLOR, "Still in force elsewhere:");
                add_wrapping(list, DIM_COLOR, in);
            }
        }
        heap_caps_free(in);
    }
    if (in_force && w->uncertain) {
        add_wrapping(list, AMBER, "No area details were available, so this may be cancelled in whole or in part.");
    }
    if (in_force && w->details[0] == '\0' && w->sub[0] != '\0') {
        add_wrapping(list, TEXT_COLOR, w->sub);
    }

    if (in_force && w->summary[0] != '\0') {
        add_gap(list, 4);
        add_wrapping(list, text, w->summary);
    }
    if (in_force && w->advice[0] != '\0') {
        add_gap(list, 4);
        add_wrapping(list, DIM_COLOR, w->advice);
    }
    if (in_force && w->next[0] != '\0') {
        add_gap(list, 4);
        snprintf(buf, sizeof(buf), "Next update: %s", w->next);
        add_wrapping(list, DIM_COLOR, buf);
    }
    add_gap(list, 18);
}

bool ui_warnings_is_open(void)
{
    return s_overlay != NULL;
}

void ui_warnings_open(void)
{
    if (s_overlay != NULL) {
        return;
    }
    ui_clock_wx_suspend();
    s_overlay = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_overlay);
    lv_obj_set_size(s_overlay, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_style_bg_color(s_overlay, lv_color_hex(BG_COLOR), 0);
    lv_obj_set_style_bg_opa(s_overlay, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(s_overlay, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_overlay, tap_cb, LV_EVENT_CLICKED, NULL);

    const char *place = ui_get_cfg()->weather_place;
    char heading[96];
    if (place[0] != '\0') {
        snprintf(heading, sizeof(heading), "Weather warnings for %s", place);
    } else {
        snprintf(heading, sizeof(heading), "Weather warnings");
    }
    lv_obj_t *head = add_label(s_overlay, &gcal_font_20, HEAD_COLOR, heading);
    lv_obj_set_width(head, 560);
    lv_label_set_long_mode(head, LV_LABEL_LONG_DOT);
    lv_obj_align(head, LV_ALIGN_TOP_LEFT, 32, 20);
    s_time_label = add_label(s_overlay, &gcal_font_20, HEAD_COLOR, "00:00");
    lv_obj_align(s_time_label, LV_ALIGN_TOP_RIGHT, -32, 20);
    s_time_timer = lv_timer_create(time_tick_cb, 1000, NULL);
    time_tick_cb(NULL);

    lv_obj_t *list = lv_obj_create(s_overlay);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, LV_HOR_RES - 64, LV_VER_RES - 72);
    lv_obj_align(list, LV_ALIGN_TOP_LEFT, 32, 60);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list, 6, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_add_flag(list, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(list, tap_cb, LV_EVENT_CLICKED, NULL);

    const time_t now = time(NULL);
    int shown = 0;
    const ha_warnings_t *ws = ha_warnings_acquire();
    if (ws != NULL) {
        /* In force first, then the cancelled; anything past its expiry is gone. */
        for (int pass = 0; pass < 2; pass++) {
            for (int i = 0; i < ws->count; i++) {
                const ha_warning_t *w = &ws->w[i];
                if (!ha_warn_is_current(w, now) || (pass == 0) == w->cancelled) {
                    continue;
                }
                add_bulletin(list, w, pass == 0);
                shown++;
            }
        }
    }
    ha_warnings_release();
    if (shown == 0) {
        add_wrapping(list, TEXT_COLOR, ws == NULL ? "No warning information yet - it is fetched from Home Assistant "
                                                    "every few minutes."
                                                  : "No weather warnings are in force.");
    }
    lv_obj_t *foot = add_wrapping(list, DIM_COLOR,
        "From the Bureau of Meteorology. A warning is listed for the areas it names, which may not include "
        "your address: check the areas and the BOM's own advice.");
    (void)foot;

    lv_indev_t *indev = lv_indev_get_act();
    if (indev != NULL) {
        lv_indev_wait_release(indev);
    }
    ESP_LOGI(TAG, "open (%d bulletin(s))", shown);
}

void ui_warnings_close(void)
{
    if (s_overlay != NULL) {
        delete_overlay();
        ESP_LOGI(TAG, "closed (idle)");
    }
}
