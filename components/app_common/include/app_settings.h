#pragma once
/*
 * Shared configuration model.
 *
 * This struct is populated once at boot (from NVS, written there by the
 * provisioning web form - see components/provisioning) and then read by
 * the Wi-Fi connect step, the Google Calendar client and the UI. Nothing
 * else needs to know how it got there.
 */

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define APP_SETTINGS_MAX_CALENDARS   8
#define APP_SETTINGS_MAX_STR         96
#define APP_SETTINGS_MAX_KEY         2200   /* PEM RSA private keys are ~1.7KB */
#define APP_SETTINGS_MAX_TZ          64
#define APP_SETTINGS_MAX_HA_TOKEN    256    /* HA long-lived access tokens are ~180 chars */
#define APP_SETTINGS_MAX_CAL_ID      220    /* fits a Google calendar ID (short)
                                                or an ICS feed URL (some hosts'
                                                secret/token URLs run long) */

typedef enum {
    APP_CAL_SOURCE_GOOGLE = 0, /* fetched via the service account + Calendar API,
                                   id is a Google calendar ID ("primary" or
                                   "abc123@group.calendar.google.com") */
    APP_CAL_SOURCE_ICS = 1,    /* fetched as a plain HTTPS GET, id is the feed's
                                   URL (e.g. a calendar's "Secret address in
                                   iCal format") - for calendars that can't be
                                   shared with the service account at all, even
                                   ones already imported into a Google
                                   calendar. Recurring (RRULE) events aren't
                                   expanded yet - see ics_client.c. */
} app_cal_source_t;

typedef struct {
    app_cal_source_t source;
    char id[APP_SETTINGS_MAX_CAL_ID];   /* meaning depends on source - see
                                            app_cal_source_t above */
    char label[40];                     /* Short name shown in the UI */
    uint32_t color;                     /* 0xRRGGBB, shown as the calendar's colour
                                            everywhere (month dots, week/day blocks,
                                            up-next strip, legend chip) */
    bool enabled;                       /* Toggleable from the on-screen legend */
    bool daily_only;                    /* When set, this calendar is only fetched
                                            once per local calendar day (on the first
                                            refresh cycle on or after local midnight,
                                            and once at startup) rather than every
                                            refresh_interval_s like normal - for feeds
                                            that barely ever change (a public holidays
                                            ICS, say) or a flaky third-party host not
                                            worth hammering. Its events are carried
                                            forward untouched on the cycles in
                                            between; see gcal_client.c's
                                            gcal_refresh_all(). A failed daily fetch
                                            still retries on the next regular cycle -
                                            the once-a-day quiet only kicks in after
                                            it has actually succeeded that day. */
} app_calendar_cfg_t;

typedef struct {
    /* Wi-Fi */
    char wifi_ssid[APP_SETTINGS_MAX_STR];
    char wifi_password[APP_SETTINGS_MAX_STR];

    /* Google service account (see README "Google Cloud setup").
     * private_key is the PEM block exactly as it appears in the
     * downloaded JSON key file's "private_key" field (with real
     * newlines, not "\n" escapes - the provisioning form does that
     * conversion for you). */
    char sa_client_email[APP_SETTINGS_MAX_STR];
    char sa_private_key_pem[APP_SETTINGS_MAX_KEY];

    /* Calendars to display, each with its own colour - mirrors how the
     * Google Calendar app lets you assign a colour per calendar. */
    app_calendar_cfg_t calendars[APP_SETTINGS_MAX_CALENDARS];
    uint8_t calendar_count;

    /* POSIX TZ string, e.g. "AEST-10AEDT,M10.1.0,M4.1.0/3" for
     * Australia/Melbourne. Used directly with setenv("TZ", ...); tzset(). */
    char posix_tz[APP_SETTINGS_MAX_TZ];

    /* How often to re-poll the Calendar API, in seconds. */
    uint32_t refresh_interval_s;

    /* HTTPS URL of a firmware .bin to fetch on a manual "Check for
     * update" (see the gear-icon settings dialog / ota_update.c).
     * Optional - left blank, that option just reports there's nothing
     * configured. */
    char ota_url[192];

    /* Idle time before the backlight turns off (see ui_screensaver.c).
     * 0 means never sleep. */
    uint32_t screen_timeout_s;

    /* Hour range (24h clock, start inclusive/end exclusive) shown in the
     * week/day views' timed-event grid - see HOUR_START/HOUR_END in
     * ui_day.c and ui_week.c. */
    uint8_t view_start_hour;
    uint8_t view_end_hour;

    /* Clock style for every time the display shows (config page -> Time format): false = 12-hour
     * with AM/PM (the default), true = 24-hour. See time_fmt.h. */
    bool clock_24h;

    /* Which face the ambient clock has (config page -> Ambient clock style): 0 = the big classic clock (the default),
     * 1 = a smaller clock with a weather summary and wind compass (see calendar_ui/ui_clock_wx.c). Changed live, with no
     * restart, by the gear menu's clock button (ui_clock_set_style()); a change on the config page restarts the display
     * like the other settings. */
    uint8_t clock_style;

    /* How many days around "now" to keep fetched/cached (see
     * gcal_refresh_all()'s window_past_days/window_future_days) - wide
     * enough that paging around in month/week view doesn't need a fresh
     * fetch, but each extra day is more events to pull, parse and hold in
     * RAM every cycle. Configurable (config_web.c only, not the initial
     * setup portal - same as screen_timeout_s/view_*_hour below) so a
     * wide window can be dialed back if it turns out to cost more than
     * it's worth, without needing a firmware change either way. */
    uint16_t fetch_past_days;
    uint16_t fetch_future_days;

    /* How many days a link saved with "Save for later" (from the news feed and "On this day" pages) is kept before it
     * expires. 1-90, default APP_SETTINGS_DEFAULT_READ_LATER_DAYS. See components/readlater. */
    uint16_t read_later_days;

    /* Password for the runtime config web server (see config_web.c) -
     * everything configurable except Wi-Fi, reachable over the LAN while
     * the device is running normally (unlike the AP-mode setup portal,
     * which only runs before Wi-Fi is configured at all). Set via the
     * gear-icon Display Settings dialog. Left blank, the web server
     * doesn't start at all - there's no "no password" mode, since that
     * would mean anyone on the LAN could rewrite the calendar list. HTTP
     * Basic Auth checks only the password half of the challenge; the
     * username is ignored, so any (or no) username works. */
    char config_web_password[64];

    /* Ambient backlight auto-dimming (GY-30/BH1750 lux sensor on the
     * shared I2C bus, PWM dimming input on GPIO16 - see board_bsp.c's
     * bsp_display_set_brightness_permille() and
     * calendar_ui/ui_screensaver.c's ambient_brightness_tick()). At/below
     * 0 lux the backlight floors out at brightness_min_pct_x10 rather than
     * going fully black; at/above brightness_max_lux it's 100%; in between
     * it ramps on a log curve (matches how the eye perceives brightness
     * better than a straight linear ramp would). Configurable via
     * config_web.c's sliders only (same "not the initial setup portal"
     * carve-out as screen_timeout_s/view_*_hour/fetch_*_days above) -
     * defaults are tuned so a normally lit room already reads as 100%.
     *
     * brightness_min_pct_x10 is in TENTHS of a percent (105-300 =
     * 10.5%-30.0%, enforced in config_web.c/prov_store.c), not whole
     * percent - a uint8_t 0-100 whole-percent field couldn't express this
     * finely enough at the dim end where it actually matters.
     *
     * The range itself was determined on real hardware, twice, 2026-09-09:
     * first with the LEDC backlight timer at its original 5kHz/10-bit,
     * which measured a hard driver cutoff at duty 12/1023 (~1.17%, 11/1023
     * doesn't light at all) and left almost no usable dimming room above
     * it ("a bit dimmer, then nothing"); then again after moving the timer
     * to 1220Hz/14-bit (see board_bsp.c's BACKLIGHT_LEDC_FREQ_HZ comment -
     * matches ESPHome's recommendation for hitting this SoC family's max
     * LEDC duty resolution), which fixed the actual dimming behaviour but
     * whose *visually useful* floor - via the same temporary live test
     * endpoint - still turned out to sit noticeably higher than the raw
     * driver cutoff, at 10.5%-30.0%. */
    uint16_t brightness_min_pct_x10;
    uint16_t brightness_max_lux;

    /* Home Assistant weather on the ambient clock (see
     * components/ha_weather). Configured via config_web.c only. A blank
     * ha_base_url turns the feature off entirely - no requests, no label.
     * Plain http:// on the LAN only (ha_weather refuses https://, which
     * would add a TLS handshake to the tight internal-RAM budget).
     * ha_token is a long-lived access token from the HA user profile page;
     * like sa_private_key_pem it's stored in NVS and written in plaintext
     * to the SD-card config backup. ha_desc_entity may be blank to show
     * the temperature only. */
    char ha_base_url[APP_SETTINGS_MAX_STR];
    char ha_token[APP_SETTINGS_MAX_HA_TOKEN];
    char ha_temp_entity[64];
    char ha_desc_entity[64];
    /* Optional second temperature sensor (e.g. a local weather station, or
     * a "feels like" sensor) and which of the two to show: 0 = ha_temp_entity,
     * 1 = ha_temp2_entity. With ha_temp2_entity blank, the first is always
     * shown whatever ha_temp_select says. */
    char ha_temp2_entity[64];
    uint8_t ha_temp_select;
    /* Weather details panel (tap the temperature on the clock - see
     * calendar_ui/ui_weather.c). Each blank entity hides its line.
     * ha_bom_prefix: the Bureau of Meteorology integration's entity prefix,
     * from which the 7-day forecast entities are built
     * (<prefix>short_text_N, icon_descriptor_N, temp_min_N, temp_max_N,
     * rain_chance_N, rain_amount_range_N, extended_text_0/1). */
    char ha_feels_entity[64];
    char ha_wind_entity[64];
    char ha_gust_entity[64];
    char ha_wdir_entity[64];
    /* The wind direction in degrees (0 = north, the way the wind comes FROM),
     * for the arrows on the wind graph; ha_wind_entity and ha_gust_entity
     * supply the speed and gust lines. Blank = no arrows. */
    char ha_wdeg_entity[64];
    char ha_rain_entity[64];
    char ha_pressure_entity[64];
    /* An indoor air quality monitor (e.g. IKEA ALPSTUGA): carbon dioxide, PM2.5 and its overall rating, on a line of the
     * weather page. A rating (ha_aq_entity's state, e.g. "good") of "poor" or worse makes the ambient clock flash an
     * alert. Blank = left out; the alert needs ha_aq_entity. */
    char ha_co2_entity[64];
    char ha_pm25_entity[64];
    char ha_aq_entity[64];
    /* A carbon monoxide sensor (e.g. an eWeLink CO alarm, ppm): shown after the air line on the weather page; above
     * 20 ppm the ambient clock flashes a red alert. Blank = left out. */
    char ha_co_entity[64];
    char ha_bom_prefix[48];
    /* Optional: the Victoria Fire Danger integration's total fire ban sensors, as the entity id up to the "today" /
     * "tomorrow" ending (e.g. sensor.north_east_total_fire_ban_). A small fire-off icon then shows beside the fire
     * danger rating on the weather clock while a total fire ban ("Yes") is declared for the day that rating is for. */
    char ha_fireban_prefix[48];
    /* Optional: the forecast district(s) you are in, as the BOM names them in its warnings (e.g. "North East"; several
     * separated by commas). A warning bulletin that cancels the warning for this district while it continues elsewhere
     * is then not counted as active. Blank = any area in force counts. See ha_weather/ha_warn_calc.h. */
    char ha_warn_area[64];
    /* The sensor graphed at the bottom of the weather details panel (24 h of
     * history, see ha_weather/ha_history.c). Blank = the temperature sensor
     * the clock is showing. */
    char ha_graph_entity[64];
    /* A second line on the same graph. Blank = the BOM observation,
     * "<ha_bom_prefix>temp" (e.g. sensor.myplace_temp). */
    char ha_graph2_entity[64];
    /* Hourly forecast for the weather panel's horizontal strip: a sensor whose
     * attributes hold datetime_N / temperature_N / condition_N /
     * precipitation_N / precipitation_probability_N for N = 0..23 (the
     * "Hourly Weather Data" template sensor). Blank = no strip. */
    char ha_hourly_entity[64];
    /* Names shown in the graph's legend; blank = the sensor's own name from
     * Home Assistant. Line 2 defaults to APP_SETTINGS_DEFAULT_HA_GRAPH2_LABEL. */
    char ha_graph_label[48];
    char ha_graph2_label[48];
    /* Shown in the weather panel's heading ("Weather for <place> - <date>").
     * Optional; same field as on main. */
    char weather_place[40];
    /* Screen lock (see calendar_ui/ui_lock.c). lock_pin is exactly 4 digits,
     * or empty for no lock at all - no lock icon, no auto-lock, never
     * locked. Set on the config web page only. Stored in plain text in NVS
     * and the SD-card backup: with only 10,000 possible PINs, hashing it
     * wouldn't stop anyone who can read the card anyway. lock_after_min:
     * lock this many minutes after the last touch, 0 = only when the
     * top-bar lock icon is tapped. */
    char lock_pin[5];
    uint16_t lock_after_min;

    /* Developer: forward the log over UDP to "host:port" (blank = off) - see
     * components/remote_log and tools/gcal_remote.py. Set on the config web
     * page. */
    char log_host[48];

    /* Two news feeds shown from the bottom corners of the ambient clock (see
     * components/rss_feed). label: a short name beside the icon; url: an RSS
     * or Atom feed (http or https). A blank url hides that icon. Set on the
     * config web page. */
    char feed_label[2][14];
    char feed_url[2][200];

    bool valid; /* true once loaded/saved successfully at least once */
} app_settings_t;

#define APP_SETTINGS_DEFAULT_REFRESH_S        300   /* 5 minutes */
#define APP_SETTINGS_DEFAULT_SCREEN_TIMEOUT_S  300   /* 5 minutes */
#define APP_SETTINGS_DEFAULT_VIEW_START_HOUR   6
#define APP_SETTINGS_DEFAULT_VIEW_END_HOUR     22
#define APP_SETTINGS_DEFAULT_FETCH_PAST_DAYS   14
#define APP_SETTINGS_DEFAULT_FETCH_FUTURE_DAYS 60
#define APP_SETTINGS_DEFAULT_READ_LATER_DAYS   14
#define APP_SETTINGS_MAX_READ_LATER_DAYS       90
#define APP_SETTINGS_DEFAULT_BRIGHTNESS_MIN_PCT_X10 105 /* 10.5% - backlight floor in full dark,
                                                             the bottom of the measured-good range */
/* Entities that name a place are not preset: blank until set on the config page. The weather stays off while the
 * temperature sensor is blank, and a blank description / feels-like / forecast prefix just leaves that part out.
 * (A config saved before a field existed gets these values; one that has the field keeps what it has.) */
#define APP_SETTINGS_DEFAULT_HA_TEMP_ENTITY ""
#define APP_SETTINGS_DEFAULT_HA_DESC_ENTITY ""
#define APP_SETTINGS_DEFAULT_HA_FEELS_ENTITY    ""
#define APP_SETTINGS_DEFAULT_HA_WIND_ENTITY     "sensor.wind_speed"
#define APP_SETTINGS_DEFAULT_HA_GUST_ENTITY     "sensor.wind_gust"
#define APP_SETTINGS_DEFAULT_HA_WDEG_ENTITY     "sensor.wind_direction"

#define APP_SETTINGS_DEFAULT_HA_HOURLY_ENTITY   "sensor.weather_data"
#define APP_SETTINGS_DEFAULT_HA_WDIR_ENTITY     "sensor.named_wind_direction"
#define APP_SETTINGS_DEFAULT_HA_RAIN_ENTITY     "sensor.rain_accumulation"
#define APP_SETTINGS_DEFAULT_HA_PRESSURE_ENTITY "sensor.atmospheric_pressure_msl"
#define APP_SETTINGS_DEFAULT_HA_BOM_PREFIX      ""
#define APP_SETTINGS_DEFAULT_HA_GRAPH2_LABEL    ""     /* blank = the sensor's own name */
#define APP_SETTINGS_DEFAULT_WEATHER_PLACE      ""
#define APP_SETTINGS_DEFAULT_BRIGHTNESS_MAX_LUX 150     /* ~typical lit-room lux for 100% */

#ifdef __cplusplus
}
#endif
