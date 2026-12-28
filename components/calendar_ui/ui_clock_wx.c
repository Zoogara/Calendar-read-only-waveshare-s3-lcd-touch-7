/* The "clock and weather" ambient clock face (config page -> Ambient clock style). The clock itself and the date
 * are ui_clock.c's, just smaller and moved to the top left; this file is everything else on that face, modelled on
 * the front page of the weather-lcd7 / "weather" ESPHome displays:
 *
 *   - the temperature with its condition icon, the description, feels-like, rain and pressure (left)
 *   - a wind compass (right): the ring, N/E/S/W, the speed in the middle, a dot on the rim where the wind is
 *     coming from now, coloured by strength, and the "wind stick" - a short line from the rim inwards for each of
 *     the last 24 hours, pointing the way the wind came from and reaching further in the stronger it blew
 *   - gust and the recent trend under the compass, and under that a small 24-hour temperature graph (the first line
 *     of the weather panel's "Last 24 hours" graph, from the same ha_history data)
 *   - today's and tomorrow's forecast along the bottom left
 *
 * Everything comes from what ha_weather already fetches for the weather panel (the current reading, the details
 * and the 24-hour wind history), so this face costs no extra Home Assistant requests. It is only built when the
 * style is selected (ui_clock_set_style() builds or deletes it live when the gear menu's clock button is tapped, and a
 * change on the config page restarts the display), so a classic-clock display carries none of it. A reading that's missing or stale just leaves its place blank.
 *
 * Redraw is kept to what changed: labels are only touched when their text differs, and the compass is only
 * invalidated when the wind data or colours differ from what it last drew. */
#include "calendar_ui_internal.h"
#include "ui_theme.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "ha_weather.h"
#include "ha_wind_calc.h"
#include "time_fmt.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* Geometry (800x480 panel). The compass is a square object centred at (COMPASS_CX, COMPASS_CY); the ring has radius
 * RING_R and the N/E/S/W letters sit just outside it. */
#define LEFT_X        24
#define COMPASS_CX    620
#define COMPASS_CY    150
#define RING_R        80
#define COMPASS_BOX   (2 * (RING_R + 36))
#define WX_TEXT       0xBDC1C6          /* the weather text: lighter than the classic clock's, to read across a room */
#define WX_STRONG     0xE8EAED          /* temperature and wind speed */
#define WX_DIM        0x80868B          /* N/E/S/W, units */
#define STICK_GREY    0x8AA8A8
#define GRAPH_X       440               /* the temperature graph, under the compass */
#define GRAPH_Y       300
#define GRAPH_W       336
#define PLOT_X        34                /* plot inside it: room on the left for the Y numbers */
#define PLOT_Y        4
#define PLOT_W        (GRAPH_W - PLOT_X)
#define PLOT_H        80
#define GRAPH_COLOR   0x8AB4F8
#define WARN_W        28                /* the warning icon: a triangle, top right (the compass's top is at y 34) */
#define WARN_H        25
#define WARN_X        (800 - 24 - WARN_W)
#define WARN_Y        14
#define WARN_AMBER    0xF9AB00
#define WARN_RED      0xFF3B30
#define STICK_NEWEST_PCT 0             /* darken percentages: the oldest hour's line is the dimmest */
#define STICK_OLDEST_PCT 60

static lv_obj_t *s_wx;                  /* container for everything below */
static lv_obj_t *s_parent;              /* what it was created in, to rebuild it after ui_clock_wx_suspend() */
static bool s_suspended;
static int s_off_x, s_off_y;            /* the anti burn-in nudge, re-applied to a rebuilt face */
static lv_obj_t *s_icon, *s_temp, *s_desc, *s_feels, *s_rain;
static lv_obj_t *s_sun;                 /* fire danger and UV, bottom centre on the news feeds' line */
static lv_obj_t *s_ban;                 /* the total fire ban icon, just left of the fire danger rating */
static bool s_ban_wanted;               /* a ban is declared (it is only drawn while the fire / UV line is shown) */
static char s_ban_anchor[128];          /* the line it was last placed against */
static lv_obj_t *s_warn;                /* the weather warning icon, top right */
static int s_warn_n = -1;               /* what it shows: -1 = not set yet, 0 = hidden */
static bool s_warn_urgent;
static uint8_t s_warn_pct;
static lv_obj_t *s_compass;
static lv_obj_t *s_ring_dir, *s_ring_speed, *s_ring_unit, *s_card[4];
static lv_obj_t *s_gust;
static lv_obj_t *s_fc_icon[2], *s_fc_text[2];
static lv_obj_t *s_graph, *s_chart, *s_gmax, *s_gmid, *s_gmin, *s_gx[3];
static lv_chart_series_t *s_ser;
static time_t s_graph_end;              /* the history the chart shows (its end time); 0 = none yet */
static int s_graph_pct = -1;
static int32_t s_last_pct = -1;         /* the day/night level the text colours were last set for */

/* What the compass draws. A copy under our own control, taken from ha_wind under its lock, so the draw callback never
 * touches Home Assistant's data. */
typedef struct {
    bool valid;
    bool calm[HA_WIND_HOURS];
    float dir[HA_WIND_HOURS];
    float speed[HA_WIND_HOURS];
    float max;
    float now_dir;                      /* -1 = calm / none */
    uint32_t dot_color;
    uint8_t pct;                        /* day/night darkening */
} stick_t;
static stick_t s_stick, s_drawn;

/* The dot's colour by wind strength (km/h), as on the weather displays: light blue, green, orange, red. */
static uint32_t strength_color(float kmh)
{
    if (kmh <= 11.0f) {
        return 0x87EDE8;
    }
    if (kmh <= 30.0f) {
        return 0x00D26A;
    }
    if (kmh <= 60.0f) {
        return 0xFFAA2B;
    }
    return 0xFF3B30;
}

static void polar(int cx, int cy, float from_deg, float r, lv_point_t *p)
{
    float a = (from_deg - 90.0f) * (float)M_PI / 180.0f;     /* 0 = north = up, clockwise */
    p->x = (lv_coord_t)lroundf((float)cx + cosf(a) * r);
    p->y = (lv_coord_t)lroundf((float)cy + sinf(a) * r);
}

static void compass_draw_cb(lv_event_t *e)
{
    lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
    lv_area_t a;
    lv_obj_get_coords(s_compass, &a);
    int cx = (a.x1 + a.x2) / 2, cy = (a.y1 + a.y2) / 2;

    lv_draw_arc_dsc_t ring;
    lv_draw_arc_dsc_init(&ring);
    ring.color = lv_color_hex(ui_darken(UI_COLOR_TEXT_MUTED, s_stick.pct));
    ring.width = 2;
    ring.opa = LV_OPA_COVER;
    lv_point_t c = { (lv_coord_t)cx, (lv_coord_t)cy };
    lv_draw_arc(ctx, &ring, &c, RING_R, 0, 360);

    if (!s_stick.valid) {
        return;
    }
    /* The wind stick: oldest hour first so the newest line is drawn on top. */
    if (s_stick.max > 0.0f) {
        for (int i = 0; i < HA_WIND_HOURS; i++) {
            if (s_stick.calm[i] || isnan(s_stick.speed[i]) || isnan(s_stick.dir[i]) || s_stick.speed[i] <= 0.0f) {
                continue;
            }
            float inner = (float)RING_R - 0.5f * (float)RING_R * s_stick.speed[i] / s_stick.max;
            lv_draw_line_dsc_t ln;
            lv_draw_line_dsc_init(&ln);
            int age_pct = STICK_OLDEST_PCT - (STICK_OLDEST_PCT - STICK_NEWEST_PCT) * i / (HA_WIND_HOURS - 1);
            ln.color = lv_color_hex(ui_darken(ui_darken(STICK_GREY, (uint8_t)age_pct), s_stick.pct));
            ln.width = 2;
            ln.opa = LV_OPA_COVER;
            ln.round_start = ln.round_end = 1;
            lv_point_t p0, p1;
            polar(cx, cy, s_stick.dir[i], (float)RING_R, &p0);
            polar(cx, cy, s_stick.dir[i], inner, &p1);
            lv_draw_line(ctx, &ln, &p0, &p1);
        }
    }
    /* Where the wind is coming from now: a dot on the rim. */
    if (s_stick.now_dir >= 0.0f) {
        lv_point_t p;
        polar(cx, cy, s_stick.now_dir, (float)RING_R, &p);
        lv_draw_rect_dsc_t dot;
        lv_draw_rect_dsc_init(&dot);
        dot.bg_color = lv_color_hex(s_stick.dot_color);
        dot.bg_opa = LV_OPA_COVER;
        dot.radius = LV_RADIUS_CIRCLE;
        lv_area_t da = { p.x - 8, p.y - 8, p.x + 8, p.y + 8 };
        lv_draw_rect(ctx, &dot, &da);
    }
}

static void details_pressed_cb(lv_event_t *e)
{
    (void)e;
    ui_weather_open();
}

/* Tap the warning icon for the warnings screen (ui_warnings.c) - on PRESSED, like the weather. */
static void warn_pressed_cb(lv_event_t *e)
{
    (void)e;
    ui_warnings_open();
}

/* A filled triangle with an exclamation mark: amber, or red for the most urgent kinds, darkened with the clock. */
static void warn_draw_cb(lv_event_t *e)
{
    lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
    lv_area_t a;
    lv_obj_get_coords(s_warn, &a);
    lv_point_t tri[3] = {
        { (lv_coord_t)((a.x1 + a.x2) / 2), (lv_coord_t)(a.y1 + 2) },
        { (lv_coord_t)(a.x1 + 2), (lv_coord_t)(a.y2 - 2) },
        { (lv_coord_t)(a.x2 - 2), (lv_coord_t)(a.y2 - 2) },
    };
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(ui_darken(s_warn_urgent ? WARN_RED : WARN_AMBER, s_warn_pct));
    d.bg_opa = LV_OPA_COVER;
    d.border_width = 0;
    lv_draw_polygon(ctx, &d, tri, 3);
    /* The "!": a bar and a dot, in the clock's background colour. */
    int cx = (a.x1 + a.x2) / 2;
    lv_draw_rect_dsc_t m;
    lv_draw_rect_dsc_init(&m);
    m.bg_color = lv_color_hex(0x000000);
    m.bg_opa = LV_OPA_COVER;
    m.radius = 1;
    lv_area_t bar = { cx - 1, a.y1 + 9, cx + 1, a.y2 - 8 };
    lv_draw_rect(ctx, &m, &bar);
    lv_area_t dot = { cx - 1, a.y2 - 5, cx + 1, a.y2 - 3 };
    lv_draw_rect(ctx, &m, &dot);
}

static void set_text(lv_obj_t *l, const char *t)
{
    if (strcmp(lv_label_get_text(l), t) != 0) {
        lv_label_set_text(l, t);
    }
}

static lv_obj_t *mk_label(lv_obj_t *parent, const lv_font_t *font)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_label_set_text(l, "");
    return l;
}

lv_obj_t *ui_clock_wx_create(lv_obj_t *parent)
{
    s_parent = parent;
    s_suspended = false;
    s_wx = lv_obj_create(parent);
    lv_obj_remove_style_all(s_wx);
    lv_obj_set_size(s_wx, 800, 480);
    lv_obj_set_pos(s_wx, 0, 0);
    lv_obj_clear_flag(s_wx, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    /* Left: icon + temperature, then three small lines. The tap-for-details area is the whole block (ui_weather_open()). */
    s_icon = mk_label(s_wx, &gcal_font_weather_48);
    lv_obj_align(s_icon, LV_ALIGN_TOP_LEFT, LEFT_X, 166);
    s_temp = mk_label(s_wx, &gcal_font_temp);
    lv_obj_align(s_temp, LV_ALIGN_TOP_LEFT, LEFT_X + 72, 187);
    s_desc = mk_label(s_wx, &gcal_font_20);
    lv_obj_align(s_desc, LV_ALIGN_TOP_LEFT, LEFT_X, 226);
    s_feels = mk_label(s_wx, &gcal_font_20);
    lv_obj_align(s_feels, LV_ALIGN_TOP_LEFT, LEFT_X, 254);
    s_rain = mk_label(s_wx, &gcal_font_20);
    lv_obj_align(s_rain, LV_ALIGN_TOP_LEFT, LEFT_X, 282);

    /* Tap the weather - this block or the compass - for the details panel, as the classic clock's weather does (on
     * PRESSED, for the same reason: the panel is open before the screensaver's next tick sees the touch). */
    lv_obj_t *hit = lv_obj_create(s_wx);
    lv_obj_remove_style_all(hit);
    lv_obj_set_size(hit, 380, 170);
    lv_obj_set_pos(hit, 0, 150);
    lv_obj_clear_flag(hit, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(hit, details_pressed_cb, LV_EVENT_PRESSED, NULL);

    /* Right: the compass. */
    s_compass = lv_obj_create(s_wx);
    lv_obj_remove_style_all(s_compass);
    lv_obj_set_size(s_compass, COMPASS_BOX, COMPASS_BOX);
    lv_obj_set_pos(s_compass, COMPASS_CX - COMPASS_BOX / 2, COMPASS_CY - COMPASS_BOX / 2);
    lv_obj_clear_flag(s_compass, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_compass, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_compass, compass_draw_cb, LV_EVENT_DRAW_MAIN_END, NULL);
    lv_obj_add_event_cb(s_compass, details_pressed_cb, LV_EVENT_PRESSED, NULL);

    static const char *const names[4] = { "N", "E", "S", "W" };
    for (int i = 0; i < 4; i++) {
        s_card[i] = mk_label(s_compass, &gcal_font_20);
        lv_label_set_text(s_card[i], names[i]);
    }
    lv_obj_align(s_card[0], LV_ALIGN_CENTER, 0, -(RING_R + 20));
    lv_obj_align(s_card[1], LV_ALIGN_CENTER, RING_R + 20, 0);
    lv_obj_align(s_card[2], LV_ALIGN_CENTER, 0, RING_R + 20);
    lv_obj_align(s_card[3], LV_ALIGN_CENTER, -(RING_R + 20), 0);

    s_ring_dir = mk_label(s_compass, &gcal_font_20);
    lv_obj_align(s_ring_dir, LV_ALIGN_CENTER, 0, -34);
    s_ring_speed = mk_label(s_compass, &gcal_font_temp);
    lv_obj_align(s_ring_speed, LV_ALIGN_CENTER, 0, 0);
    s_ring_unit = mk_label(s_compass, &gcal_font_20);
    lv_obj_align(s_ring_unit, LV_ALIGN_CENTER, 0, 34);

    s_gust = mk_label(s_wx, &gcal_font_18);
    lv_obj_align(s_gust, LV_ALIGN_TOP_MID, COMPASS_CX - 400, COMPASS_CY + RING_R + 34);

    /* Bottom: today's and tomorrow's forecast, an icon and one line each. */
    for (int i = 0; i < 2; i++) {
        s_fc_icon[i] = mk_label(s_wx, &gcal_font_weather_24);
        lv_obj_align(s_fc_icon[i], LV_ALIGN_TOP_LEFT, LEFT_X, 332 + i * 32);
        s_fc_text[i] = mk_label(s_wx, &gcal_font_20);
        lv_label_set_long_mode(s_fc_text[i], LV_LABEL_LONG_DOT);
        lv_obj_set_size(s_fc_text[i], 392 - LEFT_X - 44, lv_font_get_line_height(&gcal_font_20));   /* one line: a fixed height is what makes LONG_DOT cut the text */
        lv_obj_align(s_fc_text[i], LV_ALIGN_TOP_LEFT, LEFT_X + 44, 332 + i * 32);
    }

    /* The temperature graph: a line over a couple of faint gridlines, the Y range's ends and three times. */
    s_graph = lv_obj_create(s_wx);
    lv_obj_remove_style_all(s_graph);
    lv_obj_set_size(s_graph, GRAPH_W, PLOT_Y + PLOT_H + 22);
    lv_obj_set_pos(s_graph, GRAPH_X, GRAPH_Y);
    lv_obj_clear_flag(s_graph, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_graph, LV_OBJ_FLAG_HIDDEN);
    s_chart = lv_chart_create(s_graph);
    lv_obj_set_size(s_chart, PLOT_W, PLOT_H);
    lv_obj_set_pos(s_chart, PLOT_X, PLOT_Y);
    lv_obj_set_style_pad_all(s_chart, 0, 0);
    lv_obj_set_style_bg_opa(s_chart, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_chart, 0, 0);
    lv_obj_set_style_line_color(s_chart, lv_color_hex(0x2A2C2E), LV_PART_MAIN);
    lv_obj_set_style_line_width(s_chart, 1, LV_PART_MAIN);
    lv_obj_set_style_size(s_chart, 0, LV_PART_INDICATOR);       /* plain line, no dots */
    lv_obj_set_style_line_width(s_chart, 2, LV_PART_ITEMS);
    lv_obj_clear_flag(s_chart, LV_OBJ_FLAG_CLICKABLE);
    lv_chart_set_type(s_chart, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(s_chart, HA_HISTORY_POINTS);
    lv_chart_set_div_line_count(s_chart, 3, 5);
    s_ser = lv_chart_add_series(s_chart, lv_color_hex(GRAPH_COLOR), LV_CHART_AXIS_PRIMARY_Y);
    s_gmax = mk_label(s_graph, &gcal_font_14);
    lv_obj_set_width(s_gmax, PLOT_X - 4);
    lv_obj_set_style_text_align(s_gmax, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(s_gmax, 0, 0);
    s_gmid = mk_label(s_graph, &gcal_font_14);
    lv_obj_set_width(s_gmid, PLOT_X - 4);
    lv_obj_set_style_text_align(s_gmid, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(s_gmid, 0, PLOT_Y + PLOT_H / 2 - 8);      /* centred on the middle grid line */
    s_gmin = mk_label(s_graph, &gcal_font_14);
    lv_obj_set_width(s_gmin, PLOT_X - 4);
    lv_obj_set_style_text_align(s_gmin, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(s_gmin, 0, PLOT_Y + PLOT_H - 14);
    for (int i = 0; i < 3; i++) {
        s_gx[i] = mk_label(s_graph, &gcal_font_14);
        lv_obj_set_width(s_gx[i], 70);
        lv_obj_set_style_text_align(s_gx[i], i == 0 ? LV_TEXT_ALIGN_LEFT : i == 1 ? LV_TEXT_ALIGN_CENTER : LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(s_gx[i], PLOT_X + (PLOT_W - 70) * i / 2, PLOT_Y + PLOT_H + 4);
    }
    s_sun = mk_label(s_wx, &gcal_font_14);
    lv_label_set_recolor(s_sun, true);
    lv_obj_align(s_sun, LV_ALIGN_BOTTOM_MID, 0, -18);
    s_ban = mk_label(s_wx, &gcal_font_icon_fireban);
    lv_label_set_text(s_ban, "\xF3\xB1\x9C\xA2");
    lv_obj_add_flag(s_ban, LV_OBJ_FLAG_HIDDEN);
    s_ban_wanted = false;
    s_ban_anchor[0] = '\0';

    /* The weather warning icon: shown only while a BOM warning is active (ui_clock_wx_update()). */
    s_warn = lv_obj_create(s_wx);
    lv_obj_remove_style_all(s_warn);
    lv_obj_set_size(s_warn, WARN_W, WARN_H);
    lv_obj_set_pos(s_warn, WARN_X, WARN_Y);
    lv_obj_clear_flag(s_warn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_warn, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_ext_click_area(s_warn, 30);      /* a small icon: a generous touch area */
    lv_obj_add_event_cb(s_warn, warn_draw_cb, LV_EVENT_DRAW_MAIN_END, NULL);
    lv_obj_add_event_cb(s_warn, warn_pressed_cb, LV_EVENT_PRESSED, NULL);
    s_warn_n = -1;
    return s_wx;
}

/* The overlay's children are being deleted (ui_clock_set_style()): forget them and what was drawn, so a later
 * ui_clock_wx_create() starts clean. */
void ui_clock_wx_destroy(void)
{
    s_wx = NULL;
    s_suspended = false;
    s_compass = NULL;
    s_sun = NULL;
    s_ban = NULL;
    s_ban_wanted = false;
    s_warn = NULL;
    s_warn_n = -1;
    s_graph = NULL;
    s_chart = NULL;
    s_ser = NULL;
    s_graph_end = 0;
    s_graph_pct = -1;
    s_last_pct = -1;
    memset(&s_drawn, 0, sizeof(s_drawn));
}

/* Internal RAM is scarce: the face's ~40 LVGL objects are given back while the weather panel (and the radar opened from
 * it) covers the clock, and rebuilt when it closes - without this the radar's free-memory check failed. */
void ui_clock_wx_suspend(void)
{
    if (s_wx != NULL) {
        lv_obj_del_async(s_wx);   /* async: the tap that opens the panel may be on one of the face's own objects */
        ui_clock_wx_destroy();
        s_suspended = true;
    }
}

void ui_clock_wx_resume(void)
{
    if (s_suspended && s_parent != NULL) {
        ui_clock_wx_create(s_parent);
        if (s_wx != NULL) {
            lv_obj_set_pos(s_wx, s_off_x, s_off_y);
        }
    }
}

/* Shows the fire ban icon beside the fire / UV line while a ban is declared and that line is up. */
static void ban_apply(const char *sun)
{
    if (s_ban == NULL) {
        return;
    }
    if (!s_ban_wanted || lv_obj_has_flag(s_sun, LV_OBJ_FLAG_HIDDEN) || sun[0] == '\0') {
        lv_obj_add_flag(s_ban, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (strcmp(s_ban_anchor, sun) != 0 || lv_obj_has_flag(s_ban, LV_OBJ_FLAG_HIDDEN)) {
        snprintf(s_ban_anchor, sizeof(s_ban_anchor), "%s", sun);
        lv_obj_update_layout(s_sun);
        lv_obj_align_to(s_ban, s_sun, LV_ALIGN_OUT_LEFT_MID, -6, 0);
    }
    lv_obj_clear_flag(s_ban, LV_OBJ_FLAG_HIDDEN);
}

void ui_clock_wx_show_sun(bool show)
{
    if (s_sun == NULL) {
        return;
    }
    if (show) {
        lv_obj_clear_flag(s_sun, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_sun, LV_OBJ_FLAG_HIDDEN);
    }
    ban_apply(lv_label_get_text(s_sun));
}

void ui_clock_wx_set_offset(int dx, int dy)
{
    s_off_x = dx;
    s_off_y = dy;
    if (s_wx != NULL) {
        lv_obj_set_pos(s_wx, dx, dy);
    }
}

/* The warning colour for a BOM fire danger rating or UV category; 0 for the safe ones (fire "Moderate" or "No Rating",
 * UV "Low"), which are drawn in the news feeds' colour. */
static uint32_t fire_color(const char *r)
{
    return strcasecmp(r, "high") == 0 ? 0xFEDD3A : strcasecmp(r, "extreme") == 0 ? 0xF78100 :
           strcasecmp(r, "catastrophic") == 0 ? 0xFF3B30 : 0;
}

static uint32_t uv_color(const char *c)
{
    return strcasecmp(c, "moderate") == 0 ? 0xFEDD3A : strcasecmp(c, "high") == 0 ? 0xF78100 :
           strcasecmp(c, "very high") == 0 ? 0xFF3B30 : strcasecmp(c, "extreme") == 0 ? 0xB57BFF : 0;
}

/* "Fire: High    UV 13 Extreme" for the bottom centre, as LVGL recolour markup. */
static void sun_line(const ha_weather_details_t *d, uint8_t pct, char *out, size_t sz)
{
    /* As the feed names: 30% of the way further to black than the day/night level. */
    const uint32_t safe = ui_darken(UI_COLOR_TEXT_MUTED, (uint8_t)(pct + (100 - pct) * 30 / 100));
    size_t n = 0;
    out[0] = '\0';
    if (d->fire[0]) {
        uint32_t c = fire_color(d->fire);
        n = snprintf(out, sz, "#%06lx %s: %s#", (unsigned long)(c ? ui_darken(c, pct) : safe),
                     d->fire_tomorrow ? "Tmrw" : "Fire", d->fire);
    }
    if (d->uv_max[0] && n < sz) {
        uint32_t c = d->uv_current ? uv_color(d->uv_cat) : 0;
        snprintf(out + n, sz - n, "%s#%06lx UV %s %s#", n ? "      " : "",
                 (unsigned long)(c ? ui_darken(c, pct) : safe), d->uv_max, d->uv_cat);
    }
}

static bool numeric(const char *s, double *out)
{
    char *end = NULL;
    double v = strtod(s, &end);
    if (s[0] == '\0' || end == s) {
        return false;
    }
    *out = v;
    return true;
}

/* "Today  11°/24°  30%  Mostly sunny." - temperatures and the chance of rain first, so when the line is too long for
 * the left column it is the end of the description that is cut. */
static void forecast_line(const ha_forecast_day_t *f, const char *name, char *out, size_t sz)
{
    int n = snprintf(out, sz, "%s  ", name);
    if (f->lo[0] && f->hi[0]) {
        n += snprintf(out + n, sz - n, "%s\xC2\xB0/%s\xC2\xB0  ", f->lo, f->hi);
    } else if (f->hi[0]) {
        n += snprintf(out + n, sz - n, "max %s\xC2\xB0  ", f->hi);
    }
    if (f->rain_chance[0]) {
        n += snprintf(out + n, sz - n, "%s%%  ", f->rain_chance);
    }
    if (f->short_text[0]) {
        n += snprintf(out + n, sz - n, "%s", f->short_text);
    }
    while (n > 0 && out[n - 1] == ' ') {
        out[--n] = '\0';
    }
}

/* The temperature graph from the 24-hour history (series 0, the temperature the clock shows): Y range in whole degrees
 * and never flatter than 2; redrawn only when the history is new or the day/night level changed. */
static void update_graph(uint8_t pct)
{
    const ha_history_t *h = ha_history_acquire();
    if (h == NULL || h->count < 1 || h->s[0].have < 2) {
        ha_history_release();
        lv_obj_add_flag(s_graph, LV_OBJ_FLAG_HIDDEN);
        s_graph_end = 0;
        return;
    }
    if (h->end != s_graph_end) {
        float lo = floorf(h->s[0].min), hi = ceilf(h->s[0].max);
        if (hi - lo < 2.0f) {
            hi = lo + 2.0f;
        }
        if (fmodf(hi - lo, 2.0f) != 0.0f) {
            hi += 1.0f;   /* an even span, so the middle grid line is a whole number */
        }
        lv_chart_set_range(s_chart, LV_CHART_AXIS_PRIMARY_Y, (lv_coord_t)lroundf(lo * 10.0f), (lv_coord_t)lroundf(hi * 10.0f));
        for (int i = 0; i < HA_HISTORY_POINTS; i++) {
            float v = h->s[0].v[i];
            lv_chart_set_value_by_id(s_chart, s_ser, i, isnan(v) ? LV_CHART_POINT_NONE : (lv_coord_t)lroundf(v * 10.0f));
        }
        lv_chart_refresh(s_chart);
        char b[16];
        snprintf(b, sizeof(b), "%.0f", (double)hi);
        set_text(s_gmax, b);
        snprintf(b, sizeof(b), "%.0f", (double)((lo + hi) / 2.0f));
        set_text(s_gmid, b);
        snprintf(b, sizeof(b), "%.0f", (double)lo);
        set_text(s_gmin, b);
        time_t t_end = h->end, t_start = t_end - (time_t)(HA_HISTORY_POINTS - 1) * h->step_s;
        time_t at[3] = { t_start, (t_start + t_end) / 2, t_end };
        for (int i = 0; i < 3; i++) {
            struct tm lt;
            localtime_r(&at[i], &lt);
            tfmt_hour(ui_get_cfg()->clock_24h, lt.tm_hour, b, sizeof(b));
            set_text(s_gx[i], b);
        }
        s_graph_end = h->end;
    }
    ha_history_release();
    if (s_graph_pct != pct) {
        lv_chart_set_series_color(s_chart, s_ser, lv_color_hex(ui_darken(GRAPH_COLOR, pct)));
        lv_obj_set_style_line_color(s_chart, lv_color_hex(ui_darken(0x2A2C2E, pct)), LV_PART_MAIN);
        lv_obj_set_style_text_color(s_gmax, ui_color(ui_darken(WX_DIM, pct)), 0);
        lv_obj_set_style_text_color(s_gmid, ui_color(ui_darken(WX_DIM, pct)), 0);
        lv_obj_set_style_text_color(s_gmin, ui_color(ui_darken(WX_DIM, pct)), 0);
        for (int i = 0; i < 3; i++) {
            lv_obj_set_style_text_color(s_gx[i], ui_color(ui_darken(WX_DIM, pct)), 0);
        }
        s_graph_pct = pct;
    }
    lv_obj_clear_flag(s_graph, LV_OBJ_FLAG_HIDDEN);
}

/* The warning icon: hidden with no active BOM warning; its colour follows urgency and the day/night level. Only
 * touched when something changed. */
static void update_warning(uint8_t pct)
{
    bool urgent = false;
    int n = ha_warnings_active(&urgent);
    if (n != s_warn_n || urgent != s_warn_urgent || pct != s_warn_pct) {
        s_warn_urgent = urgent;
        s_warn_pct = pct;
        if (n > 0) {
            lv_obj_clear_flag(s_warn, LV_OBJ_FLAG_HIDDEN);
            lv_obj_invalidate(s_warn);
        } else {
            lv_obj_add_flag(s_warn, LV_OBJ_FLAG_HIDDEN);
        }
        s_warn_n = n;
    }
}

void ui_clock_wx_update(uint8_t pct)
{
    if (s_wx == NULL) {
        return;
    }
    const uint32_t text = ui_darken(WX_TEXT, pct), strong = ui_darken(WX_STRONG, pct), dim = ui_darken(WX_DIM, pct);
    if (s_last_pct != pct) {
        lv_obj_set_style_text_color(s_icon, ui_color(strong), 0);
        lv_obj_set_style_text_color(s_temp, ui_color(strong), 0);
        lv_obj_set_style_text_color(s_ring_speed, ui_color(strong), 0);
        lv_obj_set_style_text_color(s_desc, ui_color(text), 0);
        lv_obj_set_style_text_color(s_feels, ui_color(text), 0);
        lv_obj_set_style_text_color(s_rain, ui_color(text), 0);
        lv_obj_set_style_text_color(s_gust, ui_color(text), 0);
        lv_obj_set_style_text_color(s_ring_dir, ui_color(text), 0);
        lv_obj_set_style_text_color(s_ring_unit, ui_color(dim), 0);
        for (int i = 0; i < 4; i++) {
            lv_obj_set_style_text_color(s_card[i], ui_color(dim), 0);
        }
        for (int i = 0; i < 2; i++) {
            lv_obj_set_style_text_color(s_fc_icon[i], ui_color(strong), 0);
            lv_obj_set_style_text_color(s_fc_text[i], ui_color(text), 0);
        }
        s_last_pct = pct;
    }

    char buf[160];

    /* Current conditions. */
    ha_weather_t wx;
    if (ha_weather_get(&wx)) {
        bool night = wx.night >= 0 ? (wx.night == 1) : ui_weather_is_night();
        set_text(s_icon, ui_weather_glyph(wx.cond, night));
        float t = fabsf(wx.temp_c) < 0.05f ? 0.0f : wx.temp_c;
        snprintf(buf, sizeof(buf), "%.1f\xC2\xB0" "C", (double)t);
        set_text(s_temp, buf);
        set_text(s_desc, wx.desc);
    } else {
        set_text(s_icon, "");
        set_text(s_temp, "");
        set_text(s_desc, "");
    }

    /* From the details: feels-like, rain, pressure, wind speed and gust, and the two forecast days. */
    char feels[48] = "", rain[64] = "", speed[16] = "", unit[12] = "", wdir[24] = "", gust[64] = "";
    char fc[2][160] = { "", "" };
    const char *fc_icon[2] = { "", "" };
    char sun[128] = "";
    bool ban = false;
    const ha_weather_details_t *d = ha_weather_details_acquire();
    if (d != NULL) {
        sun_line(d, pct, sun, sizeof(sun));
        ban = d->fire_ban;
        if (d->feels.value[0]) {
            snprintf(feels, sizeof(feels), "Feels like %s%s", d->feels.value, d->feels.unit);
        }
        int n = 0;
        if (d->rain.value[0]) {
            n = snprintf(rain, sizeof(rain), "Rain %s %s", d->rain.value, d->rain.unit);
        }
        if (d->pressure.value[0]) {
            snprintf(rain + n, sizeof(rain) - n, "%s%s %s", n ? "   " : "", d->pressure.value, d->pressure.unit);
        }
        double v;
        if (numeric(d->wind.value, &v)) {
            snprintf(speed, sizeof(speed), v < 10.0 ? "%.1f" : "%.0f", v);
            snprintf(unit, sizeof(unit), "%s", d->wind.unit);
        }
        snprintf(wdir, sizeof(wdir), "%s", d->wdir.value);
        if (d->gust.value[0]) {
            snprintf(gust, sizeof(gust), "Gusting %s %s", d->gust.value, d->gust.unit);
        }
        bool night = ui_weather_is_night();
        forecast_line(&d->days[0], "Today", fc[0], sizeof(fc[0]));
        forecast_line(&d->days[1], "Tomorrow", fc[1], sizeof(fc[1]));
        fc_icon[0] = ui_weather_glyph(d->days[0].icon, night);
        fc_icon[1] = ui_weather_glyph(d->days[1].icon, false);
    }
    ha_weather_details_release();
    set_text(s_feels, feels);
    set_text(s_rain, rain);
    set_text(s_sun, sun);
    s_ban_wanted = ban;
    lv_obj_set_style_text_color(s_ban, ui_color(ui_darken(WARN_RED, pct)), 0);
    ban_apply(sun);
    set_text(s_ring_speed, speed);
    set_text(s_ring_unit, unit);
    for (int i = 0; i < 2; i++) {
        set_text(s_fc_icon[i], fc_icon[i]);
        set_text(s_fc_text[i], fc[i]);
    }

    /* The wind history, for the stick and the dot. */
    stick_t next;
    memset(&next, 0, sizeof(next));
    next.now_dir = -1.0f;
    next.pct = pct;
    const ha_wind_t *w = ha_wind_acquire();
    char trend[40] = "";
    if (w != NULL && w->dir_ok) {
        next.valid = true;
        for (int i = 0; i < HA_WIND_HOURS; i++) {
            next.calm[i] = w->hr_calm[i];
            next.dir[i] = w->hr_dir[i];
            next.speed[i] = w->hr_speed[i];
            if (!isnan(w->hr_speed[i]) && w->hr_speed[i] > next.max) {
                next.max = w->hr_speed[i];
            }
        }
        next.now_dir = w->now_dir;
        next.dot_color = ui_darken(strength_color(w->now_speed), pct);
        if (w->now_dir >= 0.0f) {
            snprintf(wdir, sizeof(wdir), "%s", wind_compass16(w->now_dir));
        }
        if (w->trend >= 0.0f) {
            snprintf(trend, sizeof(trend), "Trending %s", wind_compass16(w->trend));
        }
    }
    ha_wind_release();
    set_text(s_ring_dir, wdir);
    snprintf(buf, sizeof(buf), "%s%s%s", gust, (gust[0] && trend[0]) ? "   " : "", trend);
    set_text(s_gust, buf);
    lv_obj_update_layout(s_gust);
    lv_obj_align(s_gust, LV_ALIGN_TOP_LEFT, COMPASS_CX - lv_obj_get_width(s_gust) / 2, COMPASS_CY + RING_R + 34);

    update_graph(pct);
    update_warning(pct);

    memcpy(&s_stick, &next, sizeof(s_stick));
    if (memcmp(&s_stick, &s_drawn, sizeof(s_stick)) != 0) {
        memcpy(&s_drawn, &s_stick, sizeof(s_drawn));
        lv_obj_invalidate(s_compass);
    }
}
