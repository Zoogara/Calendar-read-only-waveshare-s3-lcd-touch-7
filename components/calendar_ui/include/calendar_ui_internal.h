#pragma once
/* Shared internals between calendar_ui.c (shell) and the four view
 * modules (ui_month.c, ui_week.c, ui_day.c, ui_upnext.c). Not part of
 * the component's public API. */

#include <stdbool.h>
#include <stddef.h>
#include <time.h>
#include "lvgl.h"
#include "app_settings.h"
#include "gcal.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    UI_VIEW_MONTH = 0,
    UI_VIEW_WEEK,
    UI_VIEW_DAY,
    UI_VIEW_UPNEXT,
} ui_view_t;

/* Same glyph set as lv_font_montserrat_14/20 (LVGL's stock compiled
 * fonts) plus two extra glyphs remapped onto U+2610/U+2611 (BALLOT BOX /
 * BALLOT BOX WITH CHECK) - see gcal_font_14.c's header comment for the
 * full story. Used everywhere lv_font_montserrat_14/20 would otherwise
 * be, so any event summary starting with one of those two Unicode
 * checkbox characters (some calendars, e.g. a synced "Tasks" list, use
 * this as an ad hoc convention) renders correctly with no special-casing
 * needed at any call site. */
extern const lv_font_t gcal_font_14;
extern const lv_font_t gcal_font_20;
extern const lv_font_t gcal_font_weather;
extern const lv_font_t gcal_font_weather_48;
extern const lv_font_t gcal_font_weather_24;
extern const lv_font_t gcal_font_ampm;

/* Digits + colon only, at a size meant to be read from across a room -
 * see gcal_font_clock.c's header comment. Used only by ui_clock.c. */
extern const lv_font_t gcal_font_clock;

/* The "clock and weather" ambient clock face's fonts (ui_clock.c, ui_clock_wx.c): the clock digits at 128 px, and a
 * 48 px set of digits, "." "-" and the degree sign and "C", for the temperature and wind speed. */
extern const lv_font_t gcal_font_clock_md;
extern const lv_font_t gcal_font_temp;
/* Printable ASCII at 18 px, for the gust and trend line under the compass (ui_clock_wx.c). */
extern const lv_font_t gcal_font_18;

/* One glyph only - FontAwesome 5 Solid's "clock" icon (U+F017), for the
 * ambient-clock toggle button in calendar_ui.c's top bar. See
 * gcal_font_icon_clock.c's header comment for why this needed its own
 * standalone font rather than reusing gcal_font_20's LV_SYMBOL_* set. */
extern const lv_font_t gcal_font_icon_clock;

/* One glyph only - FontAwesome 5 Solid's "bell" icon (U+F0F3), for the
 * ambient clock's small "a reminder's pending" indicator. See
 * gcal_font_icon_bell.c's header comment for why this needed its own
 * standalone font rather than reusing gcal_font_20's LV_SYMBOL_* set. */
extern const lv_font_t gcal_font_icon_bell;

/* One glyph only - Material Design Icons' "fire-off" (U+F1722), for the weather clock's total fire ban marker. See
 * gcal_font_icon_fireban.c's header comment. */
extern const lv_font_t gcal_font_icon_fireban;

/* One glyph only - FontAwesome 5 Solid's "satellite-dish" (U+F7C0, "\xEF\x9F\x80"), the weather page's button for
 * the radar and satellite page. See gcal_font_icon_radar.c. */
extern const lv_font_t gcal_font_icon_radar;

/* --- shared context (implemented in calendar_ui.c) --- */
app_settings_t *ui_get_cfg(void);
bool ui_calendar_enabled(uint8_t calendar_index);
/* Switches the shell to the day view focused on the given day and
 * re-populates it - used by month/week views' "tap a day" handlers. */
void ui_switch_to_day(time_t day_start);

/* --- date arithmetic helpers (local time, honours the configured
 * POSIX TZ), implemented in ui_time.c --- */
time_t ui_start_of_day(time_t t);
time_t ui_add_days(time_t t, int days);
time_t ui_start_of_week(time_t t);      /* Monday-based, to match AU convention */
time_t ui_start_of_month(time_t t);
time_t ui_add_months(time_t t, int delta);
bool ui_same_local_day(time_t a, time_t b);

/* --- view modules --- */
lv_obj_t *ui_month_create(lv_obj_t *parent);
void ui_month_populate(lv_obj_t *root, time_t cursor);
void ui_month_title(time_t cursor, char *out, size_t out_sz);
/* Empties this view's rendered content (event bars, badges, chips - not
 * the view's own structural chrome, which is created once and reused)
 * without repopulating it - called when switching to a different view,
 * so a view isn't left holding a full set of event objects in RAM the
 * whole time it's hidden. Cheap to undo: the next time this view becomes
 * active, populate() rebuilds it from event_store as it already does. */
void ui_month_release(void);

lv_obj_t *ui_week_create(lv_obj_t *parent);
void ui_week_populate(lv_obj_t *root, time_t cursor);
void ui_week_title(time_t cursor, char *out, size_t out_sz);
void ui_week_release(void);

lv_obj_t *ui_day_create(lv_obj_t *parent);
void ui_day_populate(lv_obj_t *root, time_t cursor);
void ui_day_title(time_t cursor, char *out, size_t out_sz);
void ui_day_release(void);

lv_obj_t *ui_upnext_create(lv_obj_t *parent);
void ui_upnext_populate(lv_obj_t *root);
void ui_upnext_title(char *out, size_t out_sz);
void ui_upnext_release(void);

/* The alarm and timer screens (ui_alarm.c): setting them, opened by tapping the time on the ambient clock, and the
 * ringing screen, which any tap stops. */
void ui_alarm_init(void);
void ui_alarm_open(void);
void ui_alarm_close(void);
bool ui_alarm_is_open(void);
void ui_alarm_ring(bool timer);
void ui_alarm_format_left(int seconds, char *out, size_t sz);   /* "4:59", "1:04:59" */
void ui_alarm_stop(void);
bool ui_alarm_ringing(void);

/* --- screensaver (implemented in ui_screensaver.c) --- */
bool ui_screensaver_locked(void);
void ui_screensaver_show_clock(void);     /* calendar -> ambient clock, without locking */
void ui_screensaver_init(void);

/* One event scratch buffer shared by every view and the reminder check,
 * UI_EVENT_SCRATCH_MAX entries, allocated in PSRAM on first use. Safe to
 * share because every caller runs serialised under the LVGL lock (the LVGL
 * task itself, or another task holding bsp_lvgl_lock()) and is done with it
 * before returning - don't hold the pointer across a call that might use
 * it too. NULL only if no memory at all could be found (logged). */
#define UI_EVENT_SCRATCH_MAX 64
gcal_event_t *ui_event_scratch(void);
/* Runtime-only (not persisted, always true again after a reboot) on/off
 * switch for the ambient clock - see ui_screensaver.c's header comment
 * and s_clock_feature_enabled. Driven by the eye icon in calendar_ui.c's
 * top bar. */
bool ui_screensaver_clock_enabled(void);
void ui_screensaver_toggle_clock_enabled(void);

/* Screen lock (see ui_screensaver.c and ui_lock.c). Available only when a
 * 4-digit PIN is configured. lock_now() leaves the calendar for the clock
 * or screensaver straight away; unlock() is called by the keypad on the
 * right PIN and brings the calendar back. */
bool ui_screensaver_lock_available(void);
void ui_screensaver_lock_now(void);
void ui_screensaver_unlock(void);
/* The keypad was dismissed with its close key: the tap that did it mustn't
 * also count as a new touch on the clock, which would reopen the keypad. */
void ui_screensaver_keypad_dismissed(void);

/* Home Assistant condition (e.g. "mostly_sunny") -> Weather Icons glyph in
 * gcal_font_weather / gcal_font_weather_48, day or night; "" if unknown.
 * The table lives in ui_clock.c. */
const char *ui_weather_glyph(const char *cond, bool night);

/* The glyph for the current conditions, for the top bar's weather button, or ""
 * when there is no (current enough) weather to show. */
const char *ui_weather_now_glyph(void);

/* True when it's dark where the weather is: from the weather data's own day/night flag, else
 * the clock's configured day hours. For picking the night variant of an icon. */
bool ui_weather_is_night(void);

/* Weather details panel (ui_weather.c), opened by tapping the temperature
 * on the ambient clock; closed by a tap or by ui_screensaver.c after a
 * minute. */
void ui_weather_open(void);
void ui_weather_close(void);
bool ui_weather_is_open(void);

/* The BOM warnings screen (ui_warnings.c): opened by tapping the warning icon on the weather clock face. */
void ui_warnings_open(void);
void ui_warnings_close(void);
bool ui_warnings_is_open(void);

/* The event details card (ui_detail.c): touching an event in the Week, Day or Up next view opens it.
 * A view calls ui_detail_reset() as it starts redrawing, ui_detail_tag() for each event object it
 * makes (the event is copied; the object then bubbles its tap to a container that has
 * ui_detail_click_cb attached), and the card is built once, hidden, by ui_detail_init().
 * See ui_detail.c for why it is built this way. */
void ui_detail_init(void);
void ui_detail_reset(void);
void ui_detail_tag(lv_obj_t *obj, const gcal_event_t *ev);
void ui_detail_click_cb(lv_event_t *e);          /* attach to a container: LV_EVENT_CLICKED */
bool ui_detail_try_show(lv_obj_t *tagged_target);   /* for a handler that must also do its own thing */
bool ui_detail_show_index(int tagged_index);        /* for the screenshot renderer */
void ui_detail_close(void);
bool ui_detail_is_open(void);

/* The radar and satellite page (ui_radar.c), opened from the radar icon on the weather page; closed by a tap or
 * by ui_screensaver.c after five minutes untouched. ui_radar_init() starts its (parked) loader task, once. */
void ui_radar_init(void);
void ui_radar_open(void);
void ui_radar_close(void);
bool ui_radar_is_open(void);

/* The link card (ui_link.c): tapping an item on the news-feed or "On this day" page shows its address as a QR code, with
 * Save for later (the read-later list, components/readlater) and Close. Built once at startup by ui_link_init(); show copies
 * the strings, so the caller's buffers can go straight away. Only a plain web address (link_url_ok()) is shown. */
void ui_link_init(void);
void ui_link_show(const char *title, const char *url);
void ui_link_close(void);
bool ui_link_is_open(void);

/* "On this day" list (ui_history.c), opened by tapping the date on the
 * ambient clock; closed by a tap or by ui_screensaver.c after a minute. */
void ui_history_open(void);
void ui_history_close(void);
bool ui_history_is_open(void);

/* News feed list (ui_feed.c) for feed `idx` (0 bottom left, 1 bottom right),
 * opened by tapping its icon on the ambient clock; closed by a tap or by
 * ui_screensaver.c after a minute. Headings and text only. */
void ui_feed_open(int idx);
void ui_feed_close(void);
bool ui_feed_is_open(void);

/* The PIN keypad (ui_lock.c), opened and closed by ui_screensaver.c. */
void ui_lock_keypad_open(void);
void ui_lock_keypad_close(void);
bool ui_lock_keypad_is_open(void);

/* --- ambient clock (implemented in ui_clock.c) - shown by ui_screensaver.c
 * in place of the calendar once it's gone idle, while presence is still
 * detected --- */
/* Creates the (initially hidden) full-screen clock overlay on `parent`
 * (ui_screensaver.c passes lv_layer_top()). Call once, from
 * ui_screensaver_init(). */
lv_obj_t *ui_clock_create(lv_obj_t *parent);
/* Re-renders the clock for "now" - current time and day/night colour
 * choice (from ui_get_cfg()'s view_start_hour/view_end_hour). Call every
 * ~1s while the clock is the thing being shown - it's cheap to call when
 * nothing's actually changed (see its own comment) so there's no need to
 * gate calls to this on the caller's side. Presence is not this
 * function's concern: ui_screensaver.c decides when to show the clock at
 * all based on presence, this just renders it while it's showing. */
void ui_clock_update(void);

/* The "clock and weather" face (ui_clock_wx.c), built by ui_clock_create() only when the config page's Ambient clock
 * style is that one. Create makes the weather summary and wind compass as a full-screen child of the clock overlay;
 * update (once a second, from ui_clock_update()) refreshes it, `pct` being the day/night darkening; set_offset applies
 * the clock's anti-burn-in nudge. */
lv_obj_t *ui_clock_wx_create(lv_obj_t *parent);
void ui_clock_wx_update(uint8_t pct);
void ui_clock_wx_set_offset(int dx, int dy);
void ui_clock_wx_destroy(void);
/* The fire danger / UV line, hidden while an alert needs its place. */
void ui_clock_wx_show_sun(bool show);
/* Give the face's objects back / rebuild them while the weather panel is open (internal RAM). */
void ui_clock_wx_suspend(void);
void ui_clock_wx_resume(void);

/* Switches the ambient clock face live, with no restart: 0 = classic, 1 = clock, weather and wind compass. Sets
 * ui_get_cfg()->clock_style, rebuilds the overlay's contents and redraws it. Persisting the setting is the caller's job. */
void ui_clock_set_style(uint8_t style);

/* --- event reminder pop-over (implemented in ui_reminder.c) - shows a
 * timed event's details starting 15 minutes before it's due --- */
/* Creates the (initially hidden) reminder card on `parent`
 * (ui_screensaver.c passes lv_layer_top()). Call once, from
 * ui_screensaver_init(). */
void ui_reminder_init(lv_obj_t *parent);
/* Scans event_store for a timed event on an enabled calendar starting
 * within the next 15 minutes, and shows/updates/hides the pop-over
 * accordingly. `calendar_visible` should be true only while the calendar
 * itself - not the ambient clock or sleep screen - is what's currently on
 * screen; the pop-over stays hidden otherwise regardless of whether a
 * reminder is pending (see ui_reminder_has_pending() for that). Call
 * every ~1s regardless of display state - cheap, a handful of
 * event_store reads. */
void ui_reminder_tick(bool calendar_visible);
/* True whenever there's a not-yet-dismissed, not-yet-started reminder
 * candidate, independent of whether the pop-over itself is currently
 * allowed to be visible - used by ui_clock.c to decide whether to show
 * its small bell indicator while the ambient clock is up. */
bool ui_reminder_has_pending(void);

/* --- display settings dialog (implemented in ui_settings_dialog.c) --- */
void ui_settings_dialog_show(void);
/* Flips the ambient clock face (classic <-> clock with weather) at once, with no restart, and saves the setting in the
 * background. Called from the gear menu (calendar_ui.c). */
void ui_settings_toggle_clock_face(void);

#ifdef __cplusplus
}
#endif
