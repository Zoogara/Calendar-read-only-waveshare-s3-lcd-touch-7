/* Ambient clock: what ui_screensaver.c shows instead of the calendar once
 * the display's gone idle and presence is still detected. A big "HH:MM"
 * rendered in gcal_font_clock, each digit tinted with one of the user's
 * own calendar colours (cycling through whichever calendars are
 * currently enabled, so the ambient display still reads as "this
 * device's" calendar rather than a generic clock face) - loosely
 * modelled on the Google Nest Hub's ambient clock, which does the same
 * "borrow the colours already on screen" trick.
 *
 * There's no backlight PWM on this board (board_bsp.c's backlight is a
 * hard on/off GPIO via the CH422G expander), so the day/night distinction
 * here is done purely in content: colours are blended toward black
 * (ui_darken(), in ui_theme.h) rather than the panel's backlight actually
 * being turned down - vivid during daylight hours, muted at night, reusing
 * the existing view_start_hour/view_end_hour config (the same hours that
 * already decide when the calendar's own Day/Week views consider "the
 * day" to start/end). Presence is NOT handled here any more - once
 * presence has been continuously absent for long enough, ui_screensaver.c
 * takes the display out of DISPLAY_AMBIENT entirely (into its own
 * backlight-off sleep state) rather than asking this file to render an
 * even dimmer clock; see its header comment for why.
 *
 * The digit shapes changing every minute is a deliberate (if incidental)
 * anti-burn-in measure - the old noise-canvas screensaver this ambient
 * clock replaced during calendar_ui's *idle* period solved the same
 * static-image problem by literally repainting random pixels (that
 * canvas is still used for the deeper backlight-off sleep state - see
 * ui_screensaver.c). The clock's on-screen position is also nudged by a
 * few pixels every ~10 minutes for the same reason: a fixed bright region
 * against a fixed black background, held for a while, is exactly the kind
 * of static pattern that risks LC image retention on this panel.
 *
 * Kept deliberately simple: labels are re-set every tick with no manual
 * redraw calls of their own - this panel's direct_mode dual-framebuffer
 * synchronization used to need workarounds scattered through whatever
 * happened to update often, but that turned out to be a genuine bug in
 * ESP-IDF's RGB LCD driver (fixed at the source - see
 * components/esp_lcd/rgb/esp_lcd_panel_rgb.c's own header comment), not
 * something app code ever needed to work around in the first place.
 *
 * Three separate label objects, not one recolored string: when the colon
 * lived inline in the same label/string as the digits, every character
 * shared one baseline, and gcal_font_clock's colon glyph (Montserrat, like
 * most fonts, sits a colon around the x-height rather than spanning the
 * full digit height) read as low and slightly large next to the digits.
 * Splitting it into its own object turns out to fix both complaints for
 * free, with no manual size/position styling needed at all: the colon's
 * generated glyph box is itself only ~76% the height of a digit's (76px
 * vs 128px at this font size - Montserrat's colon is simply a smaller
 * shape to begin with), and s_row's flex cross-axis alignment
 * (LV_FLEX_ALIGN_CENTER) centres each child vertically by *its own* box
 * height rather than by a shared baseline - so the shorter colon object
 * lands vertically centred against the taller digit objects automatically.
 * (An earlier attempt to additionally resize/reposition the colon via
 * lv_obj_set_style_transform_zoom()/translate_y() made it render as
 * completely invisible on real hardware for reasons never fully
 * root-caused - see git history on this file if that's ever worth
 * revisiting - so it was dropped once the zoom-free layout turned out to
 * already look right without it.) */
#include "alarm.h"
#include "calendar_ui_internal.h"
#include "time_fmt.h"
#include "ui_theme.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "ha_weather.h"

#define CLOCK_H_RES 800
#define CLOCK_V_RES 480

#define DIM_PCT_DAY    0   /* full calendar colour, daylight hours */
#define DIM_PCT_NIGHT  55  /* muted, outside daylight hours */

/* Deterministic small position offsets, cycled every ~10 minutes - see
 * the file header comment. Kept well within the screen margins even at
 * the clock's largest expected size. */
static const int8_t s_jitter[][2] = {
    { 0, 0 }, { 5, -4 }, { -6, 3 }, { 3, 6 }, { -4, -6 }, { 6, 2 },
};
#define JITTER_PERIOD_MS (10U * 60U * 1000U)

static lv_obj_t *s_cont;
static lv_obj_t *s_row;
static lv_obj_t *s_hh_label;
static lv_obj_t *s_colon_label;
static lv_obj_t *s_mm_label;
static lv_obj_t *s_ampm_label;      /* "AM"/"PM" after the minutes in 12-hour style; hidden in 24-hour */
static lv_obj_t *s_bell_label;
static lv_obj_t *s_co_label;        /* "CARBON MONOXIDE 35 ppm", red, flashing, above HA_CO_ALERT_PPM */
static lv_obj_t *s_air_label;       /* "Air quality: Poor", flashing, while the indoor air rating (ha_aq_entity) is "poor" or worse */
static lv_obj_t *s_weather_row;
static lv_obj_t *s_weather_icon;
static lv_obj_t *s_weather_label;
static lv_obj_t *s_date_label;
static lv_obj_t *s_feed_btn[2];      /* NULL when that feed has no address set */
static lv_obj_t *s_feed_icon[2];
static lv_obj_t *s_feed_name[2];

/* Home Assistant condition (the description sensor's raw state) -> Weather
 * Icons glyph, day and night. The night icons replace the sun with a moon
 * where the font has one. Every codepoint here must also be in
 * gcal_font_weather.c's -r list. Unknown conditions show no icon. */
typedef struct {
    const char *cond;
    const char *day;
    const char *night;
} weather_glyph_t;

static const weather_glyph_t s_weather_glyphs[] = {
    { "clear",            "\xEF\x80\x8D" /* f00d day-sunny */,          "\xEF\x80\xAE" /* f02e night-clear */ },
    { "sunny",            "\xEF\x80\x8D" /* f00d day-sunny */,          "\xEF\x80\xAE" /* f02e night-clear */ },
    { "mostly_sunny",     "\xEF\x80\x8C" /* f00c day-sunny-overcast */, "\xEF\x82\x86" /* f086 night-alt-cloudy */ },
    { "partly_cloudy",    "\xEF\x80\x82" /* f002 day-cloudy */,         "\xEF\x82\x81" /* f081 night-alt-partly-cloudy */ },
    /* The newer Bureau of Meteorology integration also sends these hyphenated forms. */
    { "partly-cloudy-day",   "\xEF\x80\x82" /* f002 day-cloudy */,      "\xEF\x82\x81" /* f081 night-alt-partly-cloudy */ },
    { "partly-cloudy-night", "\xEF\x82\x81" /* f081 night-alt-partly-cloudy */, "\xEF\x82\x81" },
    { "cloudy",           "\xEF\x80\x93" /* f013 cloudy */,             "\xEF\x80\x93" },
    { "cyclone",          "\xEF\x81\xB3" /* f073 hurricane */,          "\xEF\x81\xB3" },
    { "tropical_cyclone", "\xEF\x81\xB3" /* f073 hurricane */,          "\xEF\x81\xB3" },
    { "dust",             "\xEF\x81\xA3" /* f063 dust */,               "\xEF\x81\xA3" },
    { "dusty",            "\xEF\x81\xA3" /* f063 dust */,               "\xEF\x81\xA3" },
    { "fog",              "\xEF\x80\x83" /* f003 day-fog */,            "\xEF\x81\x8A" /* f04a night-fog */ },
    { "haze",             "\xEF\x82\xB6" /* f0b6 day-haze */,           "\xEF\x81\x8A" /* f04a night-fog */ },
    { "hazy",             "\xEF\x82\xB6" /* f0b6 day-haze */,           "\xEF\x81\x8A" /* f04a night-fog */ },
    { "frost",            "\xEF\x81\xB6" /* f076 snowflake-cold */,     "\xEF\x81\xB6" },
    { "light_rain",       "\xEF\x80\x8B" /* f00b day-sprinkle */,       "\xEF\x80\xAB" /* f02b night-alt-sprinkle */ },
    { "light_shower",     "\xEF\x80\x89" /* f009 day-showers */,        "\xEF\x80\xA9" /* f029 night-alt-showers */ },
    { "light_showers",    "\xEF\x80\x89" /* f009 day-showers */,        "\xEF\x80\xA9" /* f029 night-alt-showers */ },
    { "shower",           "\xEF\x80\x89" /* f009 day-showers */,        "\xEF\x80\xA9" /* f029 night-alt-showers */ },
    { "showers",          "\xEF\x80\x89" /* f009 day-showers */,        "\xEF\x80\xA9" /* f029 night-alt-showers */ },
    { "heavy_shower",     "\xEF\x80\x9A" /* f01a showers */,            "\xEF\x80\x9A" },
    { "heavy_showers",    "\xEF\x80\x9A" /* f01a showers */,            "\xEF\x80\x9A" },
    { "rain",             "\xEF\x80\x99" /* f019 rain */,               "\xEF\x80\x99" },
    { "snow",             "\xEF\x80\x8A" /* f00a day-snow */,           "\xEF\x80\xAA" /* f02a night-alt-snow */ },
    { "storm",            "\xEF\x80\x90" /* f010 day-thunderstorm */,   "\xEF\x80\xAD" /* f02d night-alt-thunderstorm */ },
    { "storms",           "\xEF\x80\x90" /* f010 day-thunderstorm */,   "\xEF\x80\xAD" /* f02d night-alt-thunderstorm */ },
    { "wind",             "\xEF\x80\xA1" /* f021 windy */,              "\xEF\x80\xA1" },
    { "windy",            "\xEF\x80\xA1" /* f021 windy */,              "\xEF\x80\xA1" },
};

const char *ui_weather_glyph(const char *cond, bool night)
{
    for (size_t i = 0; i < sizeof(s_weather_glyphs) / sizeof(s_weather_glyphs[0]); i++) {
        if (strcmp(cond, s_weather_glyphs[i].cond) == 0) {
            return night ? s_weather_glyphs[i].night : s_weather_glyphs[i].day;
        }
    }
    return "";
}

const char *ui_weather_now_glyph(void)
{
    ha_weather_t wx;
    if (!ha_weather_get(&wx)) {
        return "";
    }
    /* As the clock does: Home Assistant's sun.sun, else the clock's own day hours. */
    bool night;
    if (wx.night >= 0) {
        night = (wx.night == 1);
    } else {
        time_t now = time(NULL);
        struct tm lt;
        localtime_r(&now, &lt);
        const app_settings_t *cfg = ui_get_cfg();
        night = !(lt.tm_hour >= cfg->view_start_hour && lt.tm_hour < cfg->view_end_hour);
    }
    return ui_weather_glyph(wx.cond, night);
}

bool ui_weather_is_night(void)
{
    ha_weather_t wx;
    if (ha_weather_get(&wx) && wx.night >= 0) {
        return wx.night == 1;          /* Home Assistant's sun.sun */
    }
    time_t now = time(NULL);
    struct tm lt;
    localtime_r(&now, &lt);
    const app_settings_t *cfg = ui_get_cfg();
    return !(lt.tm_hour >= cfg->view_start_hour && lt.tm_hour < cfg->view_end_hour);
}

/* Home Assistant weather, top right (see components/ha_weather). Base
 * offset from the corner; the same s_jitter nudge as the clock is added
 * on top so it doesn't sit pixel-static for hours. */
#define WEATHER_X (-24)
#define WEATHER_Y 20

/* Date, top left - mirrors the weather line's offset and jitter. Its y is
 * WEATHER_Y plus however far the temperature sits below the top of the
 * weather row (centred against the taller icon), so the two text lines are
 * level; worked out from the fonts in ui_clock_create(). */
#define DATE_X 24

/* The "clock and weather" face (ui_clock_wx.c; config page -> Ambient clock style): the same clock and date, in a
 * smaller font and up in the top left, with the weather summary and wind compass (ui_clock_wx.c) below and beside
 * them. The classic weather row in the top right is not used then. */
#define WX_CLOCK_X 24
#define WX_CLOCK_Y 8
#define WX_DATE_Y  134
static bool wx_style(void)
{
    return ui_get_cfg()->clock_style == 1;
}

/* Where the reminder bell goes when the bottom-left corner holds a feed icon. */
#define FEED_BELL_X 170
static lv_coord_t s_date_y = WEATHER_Y;
static int32_t s_last_colon_color = -1;     /* the colour last applied to the colon and the other muted text */
static int s_last_jitter_idx = -1;

static void date_pressed_cb(lv_event_t *e)
{
    (void)e;
    ui_history_open();
}

/* Tap the time to set the alarm (ui_alarm.c) - on PRESSED, like the date. Not while locked: that touch is for
 * the PIN keypad. */
static void time_pressed_cb(lv_event_t *e)
{
    (void)e;
    if (!ui_screensaver_locked()) {
        ui_alarm_open();
    }
}

/* Tap the weather for the details panel (ui_weather.c) - on PRESSED, for
 * the same reason as the date (see date_pressed_cb()'s registration). */
static void weather_pressed_cb(lv_event_t *e)
{
    (void)e;
    ui_weather_open();
}

/* The two news-feed icons, bottom left and right (ui_feed.c). */
static void feed_pressed_cb(lv_event_t *e)
{
    ui_feed_open((int)(uintptr_t)lv_event_get_user_data(e));
}

/* Everything on the clock overlay except the overlay itself - split out so ui_clock_set_style() can rebuild it. */
static void build_children(void)
{
    /* Row container holding "HH", the colon, and "MM" as three separate
     * objects (see file header comment for why) - a flex row keeps them
     * laid out side by side and the whole group centred on screen
     * without having to hand-compute each object's x position as their
     * individual widths change tick to tick. */
    s_row = lv_obj_create(s_cont);
    lv_obj_remove_style_all(s_row);
    lv_obj_set_size(s_row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_clear_flag(s_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(s_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    const bool wx = wx_style();
    const lv_font_t *clock_font = wx ? &gcal_font_clock_md : &gcal_font_clock;
    if (wx) {
        lv_obj_align(s_row, LV_ALIGN_TOP_LEFT, WX_CLOCK_X, WX_CLOCK_Y);
    } else {
        lv_obj_align(s_row, LV_ALIGN_CENTER, 0, 0);
    }

    lv_obj_add_flag(s_row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_row, time_pressed_cb, LV_EVENT_PRESSED, NULL);

    s_hh_label = lv_label_create(s_row);
    lv_label_set_recolor(s_hh_label, true);
    lv_obj_set_style_text_font(s_hh_label, clock_font, 0);

    /* No size styling needed - see file header comment for why the flex
     * row's own cross-axis centring plus the font's naturally-smaller
     * colon glyph already produce the intended size/position with zero
     * extra code (and confirmed on real hardware that a
     * transform_zoom/translate_y here breaks rendering entirely, so don't
     * reach for those again without re-testing on hardware). The one
     * remaining tweak - nudging it up a few pixels from dead-centre,
     * matched to how the eye actually reads a clock face - is done via
     * bottom-only padding rather than a transform: growing the label's
     * own LV_SIZE_CONTENT box downward (asymmetrically) shifts where the
     * row's centring lands the glyph inside it, which is layout, not a
     * post-layout visual shift, so it doesn't hit whatever broke the
     * transform approach. */
    s_colon_label = lv_label_create(s_row);
    lv_obj_set_style_text_font(s_colon_label, clock_font, 0);
    lv_obj_set_style_text_color(s_colon_label, ui_color(UI_COLOR_TEXT_MUTED), 0);
    lv_obj_set_style_pad_bottom(s_colon_label, wx ? 8 : 10, 0);
    lv_label_set_text(s_colon_label, ":");

    s_mm_label = lv_label_create(s_row);
    lv_label_set_recolor(s_mm_label, true);
    lv_obj_set_style_text_font(s_mm_label, clock_font, 0);

    /* 12-hour style: "AM"/"PM" inline after the minutes. gcal_font_clock only has the digits and
     * ":" (see its header), so this is a separate label in gcal_font_ampm (22px, just A/M/P). The
     * big top padding drops its text into the lower part of the row, level with the foot of the
     * digits (each 2px of padding moves it about 1px, as the row centres the box); it is hidden
     * (and out of the row's layout) when the clock is in 24-hour style. */
    s_ampm_label = lv_label_create(s_row);
    lv_obj_set_style_text_font(s_ampm_label, &gcal_font_ampm, 0);
    lv_obj_set_style_text_color(s_ampm_label, ui_color(UI_COLOR_TEXT_MUTED), 0);
    lv_obj_set_style_pad_left(s_ampm_label, wx ? 10 : 10, 0);
    lv_obj_set_style_pad_top(s_ampm_label, wx ? 70 : 100, 0);
    lv_obj_add_flag(s_ampm_label, LV_OBJ_FLAG_HIDDEN);

    /* Small "a reminder's pending" indicator (see ui_reminder.c) - a
     * sibling of s_row, not a child of it, so it stays put in the corner
     * regardless of s_row's own every-10-minutes jitter. Hidden by
     * default; ui_clock_update() shows it only while
     * ui_reminder_has_pending() is true. */
    s_bell_label = lv_label_create(s_cont);
    lv_label_set_text(s_bell_label, "\xEF\x83\xB3" /* U+F0F3 FontAwesome "bell" */);
    lv_obj_set_style_text_font(s_bell_label, &gcal_font_icon_bell, 0);
    /* Bottom left is the first news feed's icon when one is set - the bell
     * then sits to its right instead. */
    lv_obj_align(s_bell_label, LV_ALIGN_BOTTOM_LEFT, ui_get_cfg()->feed_url[0][0] ? FEED_BELL_X : 16, -16);
    lv_obj_add_flag(s_bell_label, LV_OBJ_FLAG_HIDDEN);

    /* Indoor air quality alert (ha_weather_air_alert()): bottom centre, between the corner icons, amber; ui_clock_update()
     * flashes it - shown on even seconds, hidden on odd - for as long as the rating is "poor" or worse. */
    s_air_label = lv_label_create(s_cont);
    lv_obj_set_style_text_font(s_air_label, &gcal_font_20, 0);
    lv_obj_set_style_text_color(s_air_label, lv_color_hex(0xF9AB00), 0);
    lv_label_set_text(s_air_label, "");
    lv_obj_align(s_air_label, LV_ALIGN_BOTTOM_MID, 0, -20);
    lv_obj_add_flag(s_air_label, LV_OBJ_FLAG_HIDDEN);

    /* Carbon monoxide alert (ha_weather_co_alert()): just above the air quality one, red, flashing the same way. */
    s_co_label = lv_label_create(s_cont);
    lv_obj_set_style_text_font(s_co_label, &gcal_font_20, 0);
    lv_obj_set_style_text_color(s_co_label, lv_color_hex(0xFF5252), 0);
    lv_label_set_text(s_co_label, "");
    lv_obj_align(s_co_label, LV_ALIGN_BOTTOM_MID, 0, -50);
    lv_obj_add_flag(s_co_label, LV_OBJ_FLAG_HIDDEN);

    /* News feeds (components/rss_feed): an RSS icon and a short label in each
     * bottom corner, only for a feed whose address is set on the config
     * page. Shown in the colon's colour like the bell and weather. Taps open
     * on PRESSED for the same reason as the date and weather above. */
    for (int i = 0; i < 2; i++) {
        const app_settings_t *cfg = ui_get_cfg();
        if (cfg->feed_url[i][0] == '\0') {
            continue;
        }
        lv_obj_t *btn = lv_obj_create(s_cont);
        lv_obj_remove_style_all(btn);
        lv_obj_set_size(btn, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_clear_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(btn, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(btn, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(btn, 8, 0);
        lv_obj_align(btn, i == 0 ? LV_ALIGN_BOTTOM_LEFT : LV_ALIGN_BOTTOM_RIGHT,
                     i == 0 ? 16 : -16, -16);
        lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(btn, 20);
        lv_obj_add_event_cb(btn, feed_pressed_cb, LV_EVENT_PRESSED, (void *)(uintptr_t)i);

        s_feed_icon[i] = lv_label_create(btn);
        lv_label_set_text(s_feed_icon[i], "\xEF\x82\x9E" /* U+F09E FontAwesome "rss" */);
        lv_obj_set_style_text_font(s_feed_icon[i], &gcal_font_icon_clock, 0);
        lv_obj_clear_flag(s_feed_icon[i], LV_OBJ_FLAG_CLICKABLE);

        s_feed_name[i] = lv_label_create(btn);
        lv_label_set_text(s_feed_name[i], cfg->feed_label[i][0] ? cfg->feed_label[i] : "News");
        lv_obj_set_style_text_font(s_feed_name[i], &gcal_font_14, 0);
        lv_obj_clear_flag(s_feed_name[i], LV_OBJ_FLAG_CLICKABLE);
        s_feed_btn[i] = btn;
    }

    /* Weather from Home Assistant: a condition icon then the temperature,
     * e.g. [cloud] "16°C", in a row so they move together - a sibling of
     * s_row like the bell, in the colon's colour. Empty when there's no
     * fresh data (or the feature is off). */
    s_weather_row = lv_obj_create(s_cont);
    lv_obj_remove_style_all(s_weather_row);
    lv_obj_set_size(s_weather_row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_clear_flag(s_weather_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(s_weather_row, LV_FLEX_FLOW_ROW);
    /* Main-axis START, not END: the row sizes itself to its contents and is
     * pinned to the corner by lv_obj_align() below. END alignment inside a
     * content-sized row pushed the icon past the row's left edge, where the
     * row clipped it - on real hardware the row measured only the
     * temperature's width and the icon never appeared. The temperature is
     * centred vertically against the taller icon; the date is moved down
     * to match (see s_date_y). */
    lv_obj_set_flex_align(s_weather_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_weather_row, 10, 0);
    lv_obj_align(s_weather_row, LV_ALIGN_TOP_RIGHT, WEATHER_X, WEATHER_Y);
    lv_obj_add_flag(s_weather_row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(s_weather_row, 24);
    lv_obj_add_event_cb(s_weather_row, weather_pressed_cb, LV_EVENT_PRESSED, NULL);

    /* Date, top left, e.g. "Sun, 4 Oct" - same font and colour as the
     * weather line opposite it. */
    s_date_y = WEATHER_Y + (lv_font_get_line_height(&gcal_font_weather) -
                            lv_font_get_line_height(&gcal_font_20)) / 2;
    s_date_label = lv_label_create(s_cont);
    lv_obj_set_style_text_font(s_date_label, &gcal_font_20, 0);
    lv_label_set_text(s_date_label, "");
    /* Tap the date for "on this day in history" (ui_history.c). On PRESSED,
     * not CLICKED: the list is open before ui_screensaver.c's next tick
     * can see the touch and wake the calendar (or open the PIN keypad). */
    lv_obj_add_flag(s_date_label, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(s_date_label, 24);
    lv_obj_add_event_cb(s_date_label, date_pressed_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_align(s_date_label, LV_ALIGN_TOP_LEFT, DATE_X, s_date_y);

    s_weather_icon = lv_label_create(s_weather_row);
    lv_obj_set_style_text_font(s_weather_icon, &gcal_font_weather, 0);
    lv_label_set_text(s_weather_icon, "");

    s_weather_label = lv_label_create(s_weather_row);
    lv_obj_set_style_text_font(s_weather_label, &gcal_font_20, 0);
    lv_label_set_text(s_weather_label, "");

    if (wx) {
        /* The weather summary and compass replace the top-right weather row; the date sits under the smaller clock. */
        lv_obj_add_flag(s_weather_row, LV_OBJ_FLAG_HIDDEN);
        s_date_y = WX_DATE_Y;
        lv_obj_align(s_date_label, LV_ALIGN_TOP_LEFT, DATE_X, s_date_y);
        ui_clock_wx_create(s_cont);
    }
}

lv_obj_t *ui_clock_create(lv_obj_t *parent)
{
    s_cont = lv_obj_create(parent);
    lv_obj_remove_style_all(s_cont);
    lv_obj_set_size(s_cont, CLOCK_H_RES, CLOCK_V_RES);
    lv_obj_set_pos(s_cont, 0, 0);
    lv_obj_clear_flag(s_cont, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(s_cont, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_cont, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_cont, LV_OBJ_FLAG_HIDDEN);
    /* Must be explicitly clickable, same reasoning as the noise canvas
     * used for the deeper sleep state: without this the wake touch's
     * hit-test would skip past this (visually opaque) overlay and land
     * on whatever calendar element is underneath. */
    lv_obj_add_flag(s_cont, LV_OBJ_FLAG_CLICKABLE);

    build_children();
    return s_cont;
}

/* Switches the clock face live (the Display Settings toggle): the contents of the overlay are deleted and built again
 * for the new style, so nothing restarts. The overlay keeps its shown/hidden state. The caches that remember what was
 * last drawn are reset so the next update paints everything. */
void ui_clock_set_style(uint8_t style)
{
    if (s_cont == NULL) {
        return;
    }
    ui_get_cfg()->clock_style = (style == 1) ? 1 : 0;
    ui_clock_wx_destroy();
    lv_obj_clean(s_cont);
    memset(s_feed_btn, 0, sizeof(s_feed_btn));
    memset(s_feed_icon, 0, sizeof(s_feed_icon));
    memset(s_feed_name, 0, sizeof(s_feed_name));
    s_last_colon_color = -1;
    s_last_jitter_idx = -1;
    s_date_y = WEATHER_Y;
    build_children();
    ui_clock_update();
}

/* Picks the colour for clock digit `digit_index` (0-3, left to right,
 * skipping the colon) by cycling through the enabled calendars in
 * cfg->calendars[] - so with e.g. 3 calendars enabled, digits use
 * calendar 0, 1, 2, 0. Falls back to UI_COLOR_ACCENT if none are
 * enabled (fresh setup, or everything toggled off from the legend). */
static uint32_t digit_base_color(int digit_index)
{
    app_settings_t *cfg = ui_get_cfg();
    uint32_t enabled_colors[APP_SETTINGS_MAX_CALENDARS];
    int enabled_count = 0;

    for (int i = 0; i < cfg->calendar_count && i < APP_SETTINGS_MAX_CALENDARS; i++) {
        if (cfg->calendars[i].enabled) {
            enabled_colors[enabled_count++] = cfg->calendars[i].color;
        }
    }

    if (enabled_count == 0) {
        return UI_COLOR_ACCENT;
    }
    return enabled_colors[digit_index % enabled_count];
}

/* Only actually touches `label` - and only when `new_text` differs from
 * what it already has - the same "de-dupe before touching LVGL"
 * reasoning that used to matter for framebuffer sync (see file header
 * comment) and still matters for its own sake: the displayed time only
 * changes once a minute, and there's no reason to mark three objects
 * dirty and re-render them every ~1s tick just to set them to the exact
 * text they already have. `last_buf` is the caller's own persistent
 * scratch space (a `static char[]` local to each call site). */
static void set_label_if_changed(lv_obj_t *label, const char *new_text, char *last_buf, size_t last_buf_sz)
{
    /* Compared with the label's own text (not a remembered copy), so a label that was just rebuilt by
     * ui_clock_set_style() is always filled in. last_buf/last_buf_sz are no longer needed. */
    (void)last_buf;
    (void)last_buf_sz;
    if (strcmp(new_text, lv_label_get_text(label)) == 0) {
        return;
    }
    lv_label_set_text(label, new_text);
}

void ui_clock_update(void)
{
    if (s_cont == NULL) {
        return; /* ui_clock_create() failed or hasn't run yet */
    }

    app_settings_t *cfg = ui_get_cfg();
    time_t now = time(NULL);
    struct tm tm_now;
    localtime_r(&now, &tm_now);

    bool is_daytime = (tm_now.tm_hour >= cfg->view_start_hour &&
                        tm_now.tm_hour < cfg->view_end_hour);
    uint8_t pct = is_daytime ? DIM_PCT_DAY : DIM_PCT_NIGHT;

    /* The hour's own digits: two ("14") in 24-hour style; in 12-hour style one or two with no
     * leading zero ("2", "10"), the row re-centring around the shorter text. A lone digit takes the
     * first digit's colour. */
    const bool h24 = cfg->clock_24h;
    char digits[4];
    tfmt_clock_hour(h24, tm_now.tm_hour, digits, sizeof(digits));
    char mins[4];
    snprintf(mins, sizeof(mins), "%02d", tm_now.tm_min);

    char hh_buf[64];
    if (digits[1] == '\0') {
        snprintf(hh_buf, sizeof(hh_buf), "#%06lx %c#",
                 (unsigned long)ui_darken(digit_base_color(0), pct), digits[0]);
    } else {
        snprintf(hh_buf, sizeof(hh_buf), "#%06lx %c##%06lx %c#",
                 (unsigned long)ui_darken(digit_base_color(0), pct), digits[0],
                 (unsigned long)ui_darken(digit_base_color(1), pct), digits[1]);
    }
    char mm_buf[64];
    snprintf(mm_buf, sizeof(mm_buf), "#%06lx %c##%06lx %c#",
             (unsigned long)ui_darken(digit_base_color(2), pct), mins[0],
             (unsigned long)ui_darken(digit_base_color(3), pct), mins[1]);

    static char s_last_hh[64] = {0};
    static char s_last_mm[64] = {0};
    set_label_if_changed(s_hh_label, hh_buf, s_last_hh, sizeof(s_last_hh));
    set_label_if_changed(s_mm_label, mm_buf, s_last_mm, sizeof(s_last_mm));
    static char s_last_ampm[4] = "?";
    if (h24) {
        lv_obj_add_flag(s_ampm_label, LV_OBJ_FLAG_HIDDEN);
        s_last_ampm[0] = '?';
    } else {
        lv_obj_clear_flag(s_ampm_label, LV_OBJ_FLAG_HIDDEN);
        set_label_if_changed(s_ampm_label, tfmt_ampm(false, tm_now.tm_hour), s_last_ampm, sizeof(s_last_ampm));
    }

    /* Plain text colour, not recolor - the colon is always one solid
     * tone, no per-run colour needed. The bell indicator (see
     * ui_reminder.c) shares this exact colour and dims with it, at
     * night, the same as everything else on this screen - it's meant to
     * be a subtle "by the way" cue, not something that stands out more
     * than the clock itself does. */
    uint32_t colon_color = ui_darken(UI_COLOR_TEXT_MUTED, pct);
    if ((int32_t)colon_color != s_last_colon_color) {
        lv_obj_set_style_text_color(s_colon_label, ui_color(colon_color), 0);
        lv_obj_set_style_text_color(s_ampm_label, ui_color(colon_color), 0);
        lv_obj_set_style_text_color(s_bell_label, ui_color(colon_color), 0);
        lv_obj_set_style_text_color(s_weather_label, ui_color(colon_color), 0);
        lv_obj_set_style_text_color(s_weather_icon, ui_color(colon_color), 0);
        lv_obj_set_style_text_color(s_date_label, ui_color(colon_color), 0);
        /* The feed icons are a notch dimmer than the rest: 30% of the way
         * further to black than whatever the day/night level is. */
        uint32_t feed_color = ui_darken(UI_COLOR_TEXT_MUTED, (uint8_t)(pct + (100 - pct) * 30 / 100));
        for (int i = 0; i < 2; i++) {
            if (s_feed_btn[i] != NULL) {
                lv_obj_set_style_text_color(s_feed_icon[i], ui_color(feed_color), 0);
                lv_obj_set_style_text_color(s_feed_name[i], ui_color(feed_color), 0);
            }
        }
        s_last_colon_color = (int32_t)colon_color;
    }

    /* The air quality alert: flashes once a second (this runs once a second) while the rating is "poor" or worse. */
    char aq[24];
    const bool air_alert = ha_weather_air_alert(aq, sizeof(aq));
    if (air_alert) {
        char msg[48];
        snprintf(msg, sizeof(msg), "Air quality: %s", aq);
        if (msg[13] >= 'a' && msg[13] <= 'z') {
            msg[13] = (char)(msg[13] - 'a' + 'A');
        }
        static char s_last_aq[48] = {0};
        set_label_if_changed(s_air_label, msg, s_last_aq, sizeof(s_last_aq));
        if (tm_now.tm_sec % 2 == 0) {
            lv_obj_clear_flag(s_air_label, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_air_label, LV_OBJ_FLAG_HIDDEN);
        }
    } else {
        lv_obj_add_flag(s_air_label, LV_OBJ_FLAG_HIDDEN);
    }

    char co[16];
    if (ha_weather_co_alert(co, sizeof(co))) {
        char msg[48];
        snprintf(msg, sizeof(msg), "Carbon monoxide: %s ppm", co);
        static char s_last_co[48] = {0};
        set_label_if_changed(s_co_label, msg, s_last_co, sizeof(s_last_co));
        if (tm_now.tm_sec % 2 == 0) {
            lv_obj_clear_flag(s_co_label, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_co_label, LV_OBJ_FLAG_HIDDEN);
        }
    } else {
        lv_obj_add_flag(s_co_label, LV_OBJ_FLAG_HIDDEN);
    }

    if (ui_reminder_has_pending()) {
        lv_obj_clear_flag(s_bell_label, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_bell_label, LV_OBJ_FLAG_HIDDEN);
    }

    /* The "clock and weather" face draws its own weather (ui_clock_wx.c); the classic top-right row is hidden then. */
    const bool wface = wx_style();
    if (wface) {
        ui_clock_wx_update(pct);
        ui_clock_wx_show_sun(!air_alert);   /* the air quality alert takes the fire / UV line's place */
    }
    ha_weather_t wx;
    char wx_buf[64] = "";
    const char *wx_icon = "";
    if (!wface && ha_weather_get(&wx)) {
        /* Day/night from HA's sun.sun; the clock's own day hours if that
         * wasn't available. */
        bool night = wx.night >= 0 ? (wx.night == 1) : !is_daytime;
        wx_icon = ui_weather_glyph(wx.cond, night);
        /* One decimal place, as Home Assistant reports it. A reading that
         * rounds to zero from below would print as "-0.0"; show "0.0". */
        float t = wx.temp_c;
        if (fabsf(t) < 0.05f) {
            t = 0.0f;
        }
        snprintf(wx_buf, sizeof(wx_buf), "%.1f\xC2\xB0" "C", (double)t);
    }
    static char s_last_wx[64] = {0};
    static char s_last_wx_icon[8] = {0};
    set_label_if_changed(s_weather_label, wx_buf, s_last_wx, sizeof(s_last_wx));
    set_label_if_changed(s_weather_icon, wx_icon, s_last_wx_icon, sizeof(s_last_wx_icon));

    /* "Sun, 4 Oct" - strftime's %a/%b are the C locale's English
     * abbreviations; the day is formatted separately to avoid a leading
     * zero (or %e's leading space). */
    char wday[8], mon[8], date_buf[72];
    strftime(wday, sizeof(wday), "%a", &tm_now);
    strftime(mon, sizeof(mon), "%b", &tm_now);
    snprintf(date_buf, sizeof(date_buf), "%s, %d %s", wday, tm_now.tm_mday, mon);
    int alarm_h, alarm_m;
    if (alarm_get(&alarm_h, &alarm_m)) {
        char h[4];
        tfmt_clock_hour(h24, alarm_h, h, sizeof(h));
        const size_t len = strlen(date_buf);
        snprintf(date_buf + len, sizeof(date_buf) - len, "    Alarm %s:%02d%s%s", h, alarm_m,
                 h24 ? "" : " ", h24 ? "" : tfmt_ampm(false, alarm_h));
    }
    const int left = alarm_timer_remaining();
    if (left > 0) {                 /* under the date; beside it on the weather face, which has no room below */
        char t[16];
        ui_alarm_format_left(left, t, sizeof(t));
        const size_t len = strlen(date_buf);
        snprintf(date_buf + len, sizeof(date_buf) - len, "%sTimer %s", wx_style() ? "    " : "\n", t);
    }
    static char s_last_date[72] = {0};
    set_label_if_changed(s_date_label, date_buf, s_last_date, sizeof(s_last_date));

    /* Nudge the whole group's position every ~10 minutes - see file
     * header comment. Applied to s_row (all three objects move together)
     * rather than any one label. */
    int jitter_idx = (lv_tick_get() / JITTER_PERIOD_MS) % (sizeof(s_jitter) / sizeof(s_jitter[0]));
    if (jitter_idx != s_last_jitter_idx) {
        if (wface) {
            lv_obj_align(s_row, LV_ALIGN_TOP_LEFT, WX_CLOCK_X + s_jitter[jitter_idx][0], WX_CLOCK_Y + s_jitter[jitter_idx][1]);
            ui_clock_wx_set_offset(s_jitter[jitter_idx][0], s_jitter[jitter_idx][1]);
        } else {
            lv_obj_align(s_row, LV_ALIGN_CENTER, s_jitter[jitter_idx][0], s_jitter[jitter_idx][1]);
        }
        lv_obj_align(s_date_label, LV_ALIGN_TOP_LEFT,
                     DATE_X + s_jitter[jitter_idx][0], s_date_y + s_jitter[jitter_idx][1]);
        lv_obj_align(s_weather_row, LV_ALIGN_TOP_RIGHT,
                     WEATHER_X + s_jitter[jitter_idx][0], WEATHER_Y + s_jitter[jitter_idx][1]);
        lv_obj_align(s_air_label, LV_ALIGN_BOTTOM_MID, s_jitter[jitter_idx][0], -20 + s_jitter[jitter_idx][1]);
        lv_obj_align(s_co_label, LV_ALIGN_BOTTOM_MID, s_jitter[jitter_idx][0], -50 + s_jitter[jitter_idx][1]);
        for (int i = 0; i < 2; i++) {
            if (s_feed_btn[i] != NULL) {
                lv_obj_align(s_feed_btn[i], i == 0 ? LV_ALIGN_BOTTOM_LEFT : LV_ALIGN_BOTTOM_RIGHT,
                             (i == 0 ? 16 : -16) + s_jitter[jitter_idx][0],
                             -16 + s_jitter[jitter_idx][1]);
            }
        }
        s_last_jitter_idx = jitter_idx;
    }
}
