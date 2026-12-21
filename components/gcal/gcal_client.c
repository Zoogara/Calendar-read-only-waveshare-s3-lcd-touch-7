#include "mbedtls/ssl.h"
#include "gcal_client.h"
#include "url_encode.h"
#include "event_text.h"
#include "event_store.h"
#include "gcal.h"
#include "jwt_auth.h"
#include "event_store.h"
#include "ics_client.h"

#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <time.h>
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "gcal_client";

/* A sync fills event_store's own scratch buffer, so its capacity is the
 * store's - see EVENT_STORE_MAX_EVENTS. */
#define MAX_FETCH_EVENTS EVENT_STORE_MAX_EVENTS

/* esp_http_client_perform() can return ESP_ERR_HTTP_EAGAIN even for a
 * blocking (non-async) client if a header/data read times out mid-transfer
 * - ESP-IDF's own esp_http_client.c comments say the caller should just
 * call perform() again on the same handle to pick up where it left off.
 * Seen in practice on a Wi-Fi link that occasionally drops/reconnects. */
static esp_err_t http_perform_with_retry(esp_http_client_handle_t client)
{
    esp_err_t err;
    for (int attempt = 0; attempt < 5; attempt++) {
        err = esp_http_client_perform(client);
        if (err != ESP_ERR_HTTP_EAGAIN) {
            return err;
        }
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    return err;
}

/* ---------------- small helpers ---------------- */

/* Only the fields the item parser below actually reads - without this,
 * each page carries full event JSON (descriptions, reminders, attendee
 * details, conference data...), measured on hardware at up to ~1.3KB per
 * event, all of which has to be received, held in PSRAM and parsed into a
 * cJSON tree. Keep in step with fetch_one_calendar()'s parser and
 * event_declined_by_owner(). */
/* At 250 events per page, 20 pages is 5000 - well past the event cap -
 * so this only ever trips if the server keeps handing back page tokens
 * (a loop), not on a genuinely busy calendar. */
#define MAX_PAGES_PER_CALENDAR 20

/* The full set carries the location and description for the details box; the lite one (location
 * only) is the fallback for a page that came back too large - see MAX_PAGE_BYTES. */
#define EVENT_FIELDS_FULL \
    "nextPageToken,items(status,summary,location,description,start,end,colorId,attendees(email,responseStatus))"
#define EVENT_FIELDS_LITE \
    "nextPageToken,items(status,summary,location,start,end,colorId,attendees(email,responseStatus))"

/* ESP-IDF's newlib doesn't provide timegm(), so convert UTC-wallclock
 * struct tm fields to a Unix timestamp ourselves. days_from_civil is
 * Howard Hinnant's constant-time civil-calendar algorithm. */
static int64_t days_from_civil(int64_t y, int m, int d)
{
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int64_t yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static time_t timegm_utc(const struct tm *tm)
{
    int64_t days = days_from_civil(tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday);
    return (time_t)(days * 86400 + tm->tm_hour * 3600 + tm->tm_min * 60 + tm->tm_sec);
}

/* Parses "YYYY-MM-DDTHH:MM:SS[.sss](Z|+HH:MM|-HH:MM)" -> UTC epoch. */
static bool parse_rfc3339_datetime(const char *s, time_t *out)
{
    struct tm tm = {0};
    int matched = sscanf(s, "%4d-%2d-%2dT%2d:%2d:%2d",
                          &tm.tm_year, &tm.tm_mon, &tm.tm_mday,
                          &tm.tm_hour, &tm.tm_min, &tm.tm_sec);
    if (matched != 6) {
        return false;
    }
    tm.tm_year -= 1900;
    tm.tm_mon -= 1;

    /* Timezone designator starts right after "HH:MM:SS" (offset 19 from
     * the start of the string), possibly preceded by ".sss" fractional
     * seconds - skip past those first. */
    const char *tzpart = s + 19;
    if (*tzpart == '.') {
        tzpart = strpbrk(tzpart, "Z+-");
    }

    int tz_offset_s = 0;
    if (tzpart != NULL && *tzpart != '\0' && *tzpart != 'Z') {
        int sign = (*tzpart == '-') ? -1 : 1;
        int tz_h = 0, tz_m = 0;
        sscanf(tzpart + 1, "%2d:%2d", &tz_h, &tz_m);
        tz_offset_s = sign * (tz_h * 3600 + tz_m * 60);
    }

    /* timegm() treats tm as UTC wall-clock fields; the string's fields
     * are local-to-tz_offset, so UTC = wall_clock - offset. */
    *out = timegm_utc(&tm) - tz_offset_s;
    return true;
}

static bool parse_date_only(const char *s, time_t *out)
{
    struct tm tm = {0};
    if (sscanf(s, "%4d-%2d-%2d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday) != 3) {
        return false;
    }
    tm.tm_year -= 1900;
    tm.tm_mon -= 1;
    /* All-day events' "date" fields are bare calendar dates with no
     * attached timezone - they mean the LOCAL day, not UTC midnight of
     * that date. Using timegm_utc() here (like parse_rfc3339_datetime does
     * for real dateTime values) anchored them to UTC midnight instead,
     * which for any timezone ahead of UTC pushed the event's end boundary
     * (Google's "end.date" is exclusive, i.e. the day after the last day
     * the event occurs) into the next LOCAL day too, making every all-day
     * event appear to span an extra day it didn't actually occur on. Local
     * midnight (mktime, using the TZ main.c sets at boot) matches how
     * ui_start_of_day() computes the day-cell boundaries these get
     * compared against in event_store_copy_range(). */
    tm.tm_isdst = -1;
    *out = mktime(&tm);
    return true;
}

struct http_resp_buf {
    char *data;
    size_t len;
    size_t cap;
};

/* A Google page is capped so that one calendar with enormous descriptions (an imported mail
 * thread, say) can't swallow the PSRAM: past this the transfer is aborted and the page is fetched
 * again without the descriptions - see fetch_one_calendar(). Set only around a Google page's request
 * (0 = no cap: ics_client.c shares this handler and its feeds are legitimately large). A global, not a
 * field of http_resp_buf, because ics_client.c's buffer struct is a smaller look-alike of that one. */
#define MAX_PAGE_BYTES (768 * 1024)
static size_t s_page_cap;
static bool s_page_overflow;

static esp_err_t http_event_handler(esp_http_client_event_t *evt)
{
    struct http_resp_buf *buf = (struct http_resp_buf *)evt->user_data;
    if (evt->event_id == HTTP_EVENT_ON_DATA && s_page_cap != 0 && buf->len + evt->data_len > s_page_cap) {
        s_page_overflow = true;
        return ESP_FAIL;
    }
    /* evt->data is already de-chunked payload during ON_DATA regardless of
     * transfer encoding when using esp_http_client_perform() - see the
     * matching comment in jwt_auth.c's http_event_handler for why
     * excluding chunked responses here silently drops response bodies. */
    if (evt->event_id == HTTP_EVENT_ON_DATA) {
        if (buf->len + evt->data_len + 1 > buf->cap) {
            size_t new_cap = (buf->len + evt->data_len + 1) * 2;
            /* MALLOC_CAP_SPIRAM - see the resp buffer's own allocation
             * comment in gcal_refresh_all(); this growth path needs the
             * same capability or a large response would start internal
             * and only partway migrate to PSRAM as it grows. */
            char *grown = heap_caps_realloc(buf->data, new_cap, MALLOC_CAP_SPIRAM);
            if (grown == NULL) {
                return ESP_FAIL;
            }
            buf->data = grown;
            buf->cap = new_cap;
        }
        memcpy(buf->data + buf->len, evt->data, evt->data_len);
        buf->len += evt->data_len;
        buf->data[buf->len] = '\0';
    }
    return ESP_OK;
}

/* Google's fixed 11-colour "event colour" palette (colorId "1".."11"),
 * used when an individual event carries its own colorId that overrides
 * its calendar's default colour (cal->color, picked once at setup time -
 * an earlier attempt to also auto-sync *calendar*-level colours from
 * Google's calendarList needed a wider OAuth scope than this app's
 * intentionally read-only credential grants, so that part was reverted).
 * These are Google's own documented, stable event-colour hex values
 * (colors.event in the Calendar API's Colors resource), hardcoded here
 * rather than fetched since they never change and fetching them would be
 * one more request for a fixed 11-entry table. */
static uint32_t event_color_from_id(const char *color_id)
{
    static const uint32_t PALETTE[] = {
        0x7986CB, /* 1 Lavender */  0x33B679, /* 2 Sage */
        0x8E24AA, /* 3 Grape */     0xE67C73, /* 4 Flamingo */
        0xF6C026, /* 5 Banana */    0xF5511D, /* 6 Tangerine */
        0x039BE5, /* 7 Peacock */   0x616161, /* 8 Graphite */
        0x3F51B5, /* 9 Blueberry */ 0x0B8043, /* 10 Basil */
        0xD60000, /* 11 Tomato */
    };
    if (color_id == NULL) {
        return 0;
    }
    int idx = atoi(color_id);
    if (idx < 1 || idx > (int)(sizeof(PALETTE) / sizeof(PALETTE[0]))) {
        return 0;
    }
    return PALETTE[idx - 1];
}

/* True if the calendar's owner declined this event. We authenticate as a
 * service account that only has calendar-level read access (shared with
 * it, not invited to individual events), so it never appears in an
 * event's attendees list itself - there's no "self: true" entry to check
 * the way a real user's own client would. What we actually have is
 * cal->id, which for a primary personal calendar *is* the owner's email
 * address, so matching that against attendees[].email is the closest
 * equivalent: it correctly hides events the calendar owner declined on
 * their main calendar, and is harmlessly a no-op on secondary/shared
 * calendars that aren't a single person's mailbox (group.calendar.google.com
 * IDs, resource calendars, etc.) where no attendee will ever match. */
static bool event_declined_by_owner(cJSON *item, const char *owner_email)
{
    if (owner_email == NULL || owner_email[0] == '\0') {
        return false;
    }
    cJSON *attendees = cJSON_GetObjectItemCaseSensitive(item, "attendees");
    if (!cJSON_IsArray(attendees)) {
        return false;
    }
    cJSON *att;
    cJSON_ArrayForEach(att, attendees) {
        cJSON *email_j = cJSON_GetObjectItemCaseSensitive(att, "email");
        cJSON *status_j = cJSON_GetObjectItemCaseSensitive(att, "responseStatus");
        if (cJSON_IsString(email_j) && cJSON_IsString(status_j) &&
            strcasecmp(email_j->valuestring, owner_email) == 0) {
            return strcmp(status_j->valuestring, "declined") == 0;
        }
    }
    return false;
}

/* Fetches one calendar's events into out[], starting at *inout_count, up
 * to max_out total. Returns whether the fetch itself succeeded (a valid
 * response was parsed - zero events in a legitimately empty calendar
 * still counts as success). Success means EVERY page arrived (or the event
 * cap was reached): if a later page fails, the events already taken from
 * earlier pages are rolled back out of out[] and this returns false, so the
 * caller can carry the calendar's previous events forward and flag the
 * sync as partial, rather than storing just its earliest events as if they
 * were all of them. One bad/unreachable calendar is logged and
 * doesn't block the others, but the caller uses this to tell "nothing to
 * show" apart from "couldn't reach anything," so a total outage doesn't
 * blank out the display's last-known-good data.
 *
 * Follows nextPageToken across multiple requests (same reused client, so
 * this doesn't reintroduce TLS-session churn) - a single 250-event page
 * silently truncated any calendar busy enough to exceed that in the
 * fetch window, which for a shared/family calendar over ~74 days is a
 * real risk, not just theoretical. */
/* The events.list URL for one calendar over the window, asking for the full or the lite field set. */
static bool build_base_url(char *out, size_t sz, const char *cal_id_enc, const char *tmin_enc,
                           const char *tmax_enc, bool with_desc)
{
    char fields_enc[320];
    if (!gcal_url_encode(with_desc ? EVENT_FIELDS_FULL : EVENT_FIELDS_LITE, fields_enc, sizeof(fields_enc))) {
        return false;
    }
    int n = snprintf(out, sz,
                     "https://www.googleapis.com/calendar/v3/calendars/%s/events"
                     "?timeMin=%s&timeMax=%s&singleEvents=true&orderBy=startTime&maxResults=250"
                     "&fields=%s",
                     cal_id_enc, tmin_enc, tmax_enc, fields_enc);
    return n > 0 && (size_t)n < sz;
}

static bool fetch_one_calendar(esp_http_client_handle_t client, const app_calendar_cfg_t *cal,
                                uint8_t calendar_index, time_t time_min, time_t time_max,
                                gcal_event_t *out, int *inout_count, int max_out)
{
    ESP_LOGI(TAG, "[%s] fetching calendar id \"%s\"", cal->label, cal->id);

    char cal_id_enc[192];
    if (!gcal_url_encode(cal->id, cal_id_enc, sizeof(cal_id_enc))) {
        ESP_LOGE(TAG, "[%s] calendar ID too long to request", cal->label);
        return false;
    }

    struct tm tmv;
    char tmin_s[24], tmax_s[24];
    gmtime_r(&time_min, &tmv);
    strftime(tmin_s, sizeof(tmin_s), "%Y-%m-%dT%H:%M:%SZ", &tmv);
    gmtime_r(&time_max, &tmv);
    strftime(tmax_s, sizeof(tmax_s), "%Y-%m-%dT%H:%M:%SZ", &tmv);

    char tmin_enc[32], tmax_enc[32];
    gcal_url_encode(tmin_s, tmin_enc, sizeof(tmin_enc));
    gcal_url_encode(tmax_s, tmax_enc, sizeof(tmax_enc));

    /* With descriptions first; dropped for the rest of this calendar if a page proves too large. */
    bool with_desc = true;
    char base_url[768];
    if (!build_base_url(base_url, sizeof(base_url), cal_id_enc, tmin_enc, tmax_enc, with_desc)) {
        ESP_LOGE(TAG, "[%s] request URL too long", cal->label);
        return false;
    }

    char page_token[256] = {0};
    int added = 0;
    int pages = 0;
    const int start_count = *inout_count;
    bool complete = false;   /* last page reached, or the event cap hit */
    bool capped = false;     /* items dropped, or later pages skipped, for the cap */

    for (;;) {
        if (pages >= MAX_PAGES_PER_CALENDAR) {
            ESP_LOGW(TAG, "[%s] still more pages after %d - giving up on this calendar",
                     cal->label, MAX_PAGES_PER_CALENDAR);
            break;   /* incomplete - rolled back below */
        }
        char url[1344]; /* base_url (up to 768) + "&pageToken=" + token_enc (up to 512) */
        if (page_token[0] != '\0') {
            char token_enc[512];
            if (!gcal_url_encode(page_token, token_enc, sizeof(token_enc))) {
                ESP_LOGW(TAG, "[%s] page token too long", cal->label);
                break;   /* incomplete - rolled back below */
            }
            snprintf(url, sizeof(url), "%s&pageToken=%s", base_url, token_enc);
        } else {
            snprintf(url, sizeof(url), "%s", base_url);
        }

        /* MALLOC_CAP_SPIRAM - same reasoning as the gcal_event_t buffer
         * below: this is a pure scratch buffer for accumulating the JSON
         * response text before parsing, no DMA/hardware constraint, and
         * plain malloc()/realloc() (see http_event_handler() above, fixed
         * to match) would otherwise contend with mbedtls's internal-RAM-
         * only TLS handshake buffers for the same small pool - especially
         * costly here since a full 250-event page can grow this well past
         * the CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL threshold anyway. */
        struct http_resp_buf resp = {.data = heap_caps_malloc(2048, MALLOC_CAP_SPIRAM), .len = 0, .cap = 2048};
        if (resp.data == NULL) {
            break;
        }
        resp.data[0] = '\0';

        esp_http_client_set_url(client, url);
        esp_http_client_set_user_data(client, &resp);

        s_page_cap = MAX_PAGE_BYTES;
        s_page_overflow = false;
        esp_err_t err = http_perform_with_retry(client);
        s_page_cap = 0;
        int status = esp_http_client_get_status_code(client);

        if (err != ESP_OK && s_page_overflow && with_desc) {
            /* This page is enormous - almost certainly long descriptions. Ask again without them
             * (the locations still come), for the rest of this calendar too. */
            ESP_LOGW(TAG, "[%s] page over %d KB with descriptions - fetching without them", cal->label,
                     MAX_PAGE_BYTES / 1024);
            free(resp.data);
            with_desc = false;
            if (!build_base_url(base_url, sizeof(base_url), cal_id_enc, tmin_enc, tmax_enc, with_desc)) {
                break;
            }
            continue;
        }
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "[%s] request failed: %s", cal->label, esp_err_to_name(err));
            free(resp.data);
            break;
        }
        if (status != 200) {
            ESP_LOGW(TAG, "[%s] HTTP %d: %.200s", cal->label, status, resp.data);
            free(resp.data);
            break;
        }

        size_t page_bytes = resp.len;
        cJSON *root = cJSON_Parse(resp.data);
        free(resp.data);
        if (root == NULL) {
            ESP_LOGW(TAG, "[%s] bad JSON in response", cal->label);
            break;
        }
        pages++;
        int added_before_page = added;

        cJSON *items = cJSON_GetObjectItemCaseSensitive(root, "items");
        if (cJSON_IsArray(items)) {
            cJSON *item;
            cJSON_ArrayForEach(item, items) {
                if (*inout_count >= max_out) {
                    capped = true;
                    break;
                }
                cJSON *status_j = cJSON_GetObjectItemCaseSensitive(item, "status");
                if (cJSON_IsString(status_j) && strcmp(status_j->valuestring, "cancelled") == 0) {
                    continue;
                }
                if (event_declined_by_owner(item, cal->id)) {
                    continue;
                }
                cJSON *start_j = cJSON_GetObjectItemCaseSensitive(item, "start");
                cJSON *end_j = cJSON_GetObjectItemCaseSensitive(item, "end");
                if (!cJSON_IsObject(start_j) || !cJSON_IsObject(end_j)) {
                    continue;
                }

                gcal_event_t ev = {0};
                cJSON *summary_j = cJSON_GetObjectItemCaseSensitive(item, "summary");
                strncpy(ev.summary,
                        (cJSON_IsString(summary_j) && summary_j->valuestring) ? summary_j->valuestring : "(No title)",
                        sizeof(ev.summary) - 1);

                cJSON *sdate = cJSON_GetObjectItemCaseSensitive(start_j, "date");
                cJSON *sdt = cJSON_GetObjectItemCaseSensitive(start_j, "dateTime");
                cJSON *edate = cJSON_GetObjectItemCaseSensitive(end_j, "date");
                cJSON *edt = cJSON_GetObjectItemCaseSensitive(end_j, "dateTime");

                bool ok = true;
                if (cJSON_IsString(sdt) && cJSON_IsString(edt)) {
                    ev.all_day = false;
                    ok = parse_rfc3339_datetime(sdt->valuestring, &ev.start) &&
                         parse_rfc3339_datetime(edt->valuestring, &ev.end);
                } else if (cJSON_IsString(sdate) && cJSON_IsString(edate)) {
                    ev.all_day = true;
                    ok = parse_date_only(sdate->valuestring, &ev.start) &&
                         parse_date_only(edate->valuestring, &ev.end);
                } else {
                    ok = false;
                }
                if (!ok) {
                    continue;
                }

                /* colorId is confirmed to be unconditionally omitted by
                 * Google for a read-only, ACL-shared service-account
                 * credential like this one - verified against both
                 * events.list() and events.get() (a clean HTTP 200, full
                 * event details, colorId simply never present) for an
                 * event whose owner-side Google UI shows an explicit
                 * colour ("Tomato") selected. This override still costs
                 * nothing to keep - it just won't fire under the current
                 * auth model, and would need real per-user OAuth sign-in
                 * (not a service account) to ever see this field. */
                cJSON *color_id_j = cJSON_GetObjectItemCaseSensitive(item, "colorId");
                uint32_t override_color = cJSON_IsString(color_id_j)
                                               ? event_color_from_id(color_id_j->valuestring)
                                               : 0;
                ev.color = override_color != 0 ? override_color : cal->color;
                ev.calendar_index = calendar_index;
                strncpy(ev.calendar_label, cal->label, sizeof(ev.calendar_label) - 1);

                /* Location and description for the details box: cleaned to plain text and parked in
                 * the event store's text pool; the event keeps only the offset. */
                cJSON *loc_j = cJSON_GetObjectItemCaseSensitive(item, "location");
                cJSON *desc_j = cJSON_GetObjectItemCaseSensitive(item, "description");
                char loc_txt[GCAL_MAX_LOCATION], desc_txt[GCAL_MAX_DESCRIPTION];
                gcal_clean_text(cJSON_IsString(loc_j) ? loc_j->valuestring : NULL, loc_txt, sizeof(loc_txt));
                gcal_clean_text(cJSON_IsString(desc_j) ? desc_j->valuestring : NULL, desc_txt, sizeof(desc_txt));
                ev.detail = event_store_detail_add(loc_txt, desc_txt, &ev.detail_gen);

                out[*inout_count] = ev;
                (*inout_count)++;
                added++;
            }
        }

        ESP_LOGI(TAG, "[%s] page %d: %u bytes, %d event(s)", cal->label, pages,
                 (unsigned)page_bytes, added - added_before_page);

        cJSON *next_token_j = cJSON_GetObjectItemCaseSensitive(root, "nextPageToken");
        bool has_next = cJSON_IsString(next_token_j) && next_token_j->valuestring[0] != '\0';
        if (has_next) {
            strncpy(page_token, next_token_j->valuestring, sizeof(page_token) - 1);
        }
        cJSON_Delete(root);

        if (!has_next || *inout_count >= max_out) {
            complete = true;
            if (has_next) {
                capped = true;   /* stopped with pages still to come */
            }
            break;
        }
    }

    if (!complete) {
        if (pages > 0) {
            ESP_LOGW(TAG, "[%s] page %d failed - discarding %d event(s) from the earlier page(s)",
                     cal->label, pages + 1, added);
        }
        *inout_count = start_count;
        return false;
    }
    if (capped) {
        ESP_LOGW(TAG, "[%s] event cap (%d) reached - this calendar's later events weren't stored",
                 cal->label, max_out);
    }
    ESP_LOGI(TAG, "[%s] %d event(s)", cal->label, added);
    return true;
}

/* Logged around every refresh attempt - kept (not just temporary debug)
 * because it's cheap and directly evidences the fix below: repeatedly
 * tearing a TLS session down and rebuilding it (esp_http_client_init()/
 * cleanup() per request) fragments the much smaller internal-SRAM pool
 * badly enough, over enough cycles, that mbedtls's RSA verification step
 * during certificate checking can no longer get a big-number allocation it
 * needs ("PK verify failed ... MBEDTLS_ERR_RSA_PUBLIC_FAILED +
 * MBEDTLS_ERR_MPI_ALLOC_FAILED" decoded from the esp-x509-crt-bundle log),
 * and the device is then stuck failing every refresh until rebooted. */
static void log_heap_state(const char *context)
{
    /* "lowest" is the internal-RAM low-water mark since this sync started
     * (see gcal_refresh_all()), tracked by the heap itself - it catches
     * dips far shorter than any periodic sample would, such as the moment
     * a large JSON response is being parsed. */
    ESP_LOGI(TAG, "%s - heap: %u free / %u largest block, internal: %u free / %u largest block / %u lowest",
             context,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
}

static esp_err_t refresh_all(const app_settings_t *cfg, int window_past_days, int window_future_days,
                             bool *out_all_ok);

esp_err_t gcal_refresh_all(const app_settings_t *cfg, int window_past_days, int window_future_days,
                            bool *out_all_ok)
{
    /* Measure this sync's internal-RAM low point on its own, not the
     * lowest since boot (see log_heap_state()). */
    heap_caps_monitor_local_minimum_free_size_start();
    int64_t t0 = esp_timer_get_time();
    esp_err_t err = refresh_all(cfg, window_past_days, window_future_days, out_all_ok);
    ESP_LOGI(TAG, "sync took %lld ms", (long long)((esp_timer_get_time() - t0) / 1000));
    heap_caps_monitor_local_minimum_free_size_stop();
    return err;
}

/* Feed connections are capped at TLS 1.2: the handshake with Facebook's feed fails under
 * TLS 1.3 (-0x7080). Everything else keeps the default - switching 1.3 off for the whole
 * firmware broke the RSS and On This Day downloads. */
/* Set by each refresh: true when it had failures and every one was a feed link that no longer
 * returns a calendar. */
static bool s_bad_feed_only;

bool gcal_last_failure_was_bad_feed_only(void)
{
    return s_bad_feed_only;
}

static esp_err_t calendar_crt_bundle_attach(void *conf)
{
    if (ics_client_is_fetching()) {
        mbedtls_ssl_conf_max_tls_version((mbedtls_ssl_config *)conf, MBEDTLS_SSL_VERSION_TLS1_2);
    }
    return esp_crt_bundle_attach(conf);
}

static esp_err_t refresh_all(const app_settings_t *cfg, int window_past_days, int window_future_days,
                             bool *out_all_ok)
{
    *out_all_ok = false;
    log_heap_state("refresh start");

    char token[1024];
    esp_err_t err = jwt_auth_get_token(cfg, token, sizeof(token));
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "could not get access token, skipping refresh");
        log_heap_state("refresh failed");
        return err;
    }

    time_t now;
    time(&now);
    time_t time_min = now - (time_t)window_past_days * 86400;
    time_t time_max = now + (time_t)window_future_days * 86400;

    /* Local midnight of "today", for the per-calendar daily_only check
     * below. Stays 0 for every calendar until its first successful fetch
     * (so daily_only calendars still fetch once at startup), and a failed
     * daily fetch leaves it unchanged so the next regular cycle retries. */
    struct tm now_lt;
    localtime_r(&now, &now_lt);
    now_lt.tm_hour = 0;
    now_lt.tm_min = 0;
    now_lt.tm_sec = 0;
    time_t today_start = mktime(&now_lt);
    static time_t s_cal_last_fetch_day[APP_SETTINGS_MAX_CALENDARS];

    /* event_store's scratch buffer (PSRAM, permanently allocated - see
     * event_store_begin_update()): filled here, published in one step at
     * the end. A failed sync just leaves it unpublished. */
    gcal_event_t *buf = event_store_begin_update();
    if (buf == NULL) {
        log_heap_state("refresh failed");
        return ESP_ERR_NO_MEM;
    }
    int count = 0;

    char auth_header[1100];
    snprintf(auth_header, sizeof(auth_header), "Bearer %s", token);

    /* One HTTP client shared across every calendar fetch this cycle (they
     * all hit the same host) instead of a fresh esp_http_client_init()/
     * cleanup() per calendar - see the log_heap_state() comment above for
     * why repeating that per-request was fragmenting internal SRAM badly
     * enough to eventually break TLS certificate verification. */
    esp_http_client_config_t http_cfg = {
        .url = "https://www.googleapis.com/calendar/v3",
        .method = HTTP_METHOD_GET,
        .event_handler = http_event_handler,
        .crt_bundle_attach = calendar_crt_bundle_attach,
        .timeout_ms = 20000,
        .buffer_size = 4096,     /* response buffer */
        /* The OAuth access token in our own Authorization header can run
         * well past esp_http_client's default 512-byte *request* buffer
         * (buffer_size_tx) once combined with the other headers it adds -
         * when that happens, http_header_generate_string() logs "Buffer
         * length is small to fit all the headers" and silently sends a
         * truncated/malformed request, which the server never responds to
         * (hangs until timeout rather than failing fast). This is a
         * request-side buffer, unrelated to and not fixed by buffer_size
         * (response) above. */
        .buffer_size_tx = 2048,
    };
    esp_http_client_handle_t client = esp_http_client_init(&http_cfg);
    if (client == NULL) {
        ESP_LOGE(TAG, "failed to init HTTP client");
        return ESP_FAIL;
    }
    esp_http_client_set_header(client, "Authorization", auth_header);

    /* Fetch every configured calendar regardless of its current
     * "enabled" flag - that flag is a UI-only show/hide toggle (tapping
     * a legend chip), so toggling it shouldn't require a network
     * round-trip. */
    int attempted = 0;
    int succeeded = 0;
    int cap_hit_by = 0;     /* calendars cut short by the event cap */
    int cap_skipped = 0;    /* calendars not fetched at all: no room left */
    int bad_feeds = 0;      /* feed links that no longer return a calendar */
    s_bad_feed_only = false;
    bool auth_header_set = true;
    for (int i = 0; i < cfg->calendar_count; i++) {
        const app_calendar_cfg_t *cal = &cfg->calendars[i];
        if (cal->id[0] == '\0') {
            continue;
        }

        /* Daily-only and already fetched (successfully) today - carry its
         * existing events forward untouched instead of hitting the
         * network, and don't count it toward attempted/succeeded (it's
         * neither - it was deliberately skipped). See daily_only's comment
         * in app_settings.h. */
        if (cal->daily_only && s_cal_last_fetch_day[i] == today_start) {
            int kept = event_store_copy_calendar((uint8_t)i, buf, MAX_FETCH_EVENTS, &count);
            ESP_LOGI(TAG, "[%s] daily-only, already fetched today - keeping %d cached event(s)",
                     cal->label, kept);
            continue;
        }

        /* No room left: skip the request rather than fetch events there's
         * nowhere to put. Deliberately not counted as attempted or failed -
         * a persistent cap would otherwise turn into a retry every
         * RETRY_BACKOFF_S, forever. Logged instead (and summarised below). */
        if (count >= MAX_FETCH_EVENTS) {
            ESP_LOGW(TAG, "[%s] skipped - event cap (%d) already reached", cal->label, MAX_FETCH_EVENTS);
            cap_skipped++;
            continue;
        }

        attempted++;
        int count_before = count;
        bool ok;
        if (cal->source == APP_CAL_SOURCE_ICS) {
            /* The Google OAuth bearer token has no business going to an
             * arbitrary third-party ICS host - strip it before this
             * request and restore it before the next Google one. */
            if (auth_header_set) {
                esp_http_client_delete_header(client, "Authorization");
                auth_header_set = false;
            }
            ok = ics_client_fetch(client, cal, (uint8_t)i, time_min, time_max, buf, &count, MAX_FETCH_EVENTS);
        } else {
            if (!auth_header_set) {
                esp_http_client_set_header(client, "Authorization", auth_header);
                auth_header_set = true;
            }
            ok = fetch_one_calendar(client, cal, (uint8_t)i, time_min, time_max, buf, &count, MAX_FETCH_EVENTS);
        }
        if (ok && count_before < MAX_FETCH_EVENTS && count >= MAX_FETCH_EVENTS) {
            cap_hit_by++;
        }
        if (ok) {
            succeeded++;
            /* Only after a real success does daily_only go quiet for the
             * rest of the day - a failed daily fetch leaves the marker
             * untouched so the next cycle retries. */
            if (cal->daily_only) {
                s_cal_last_fetch_day[i] = today_start;
            }
        } else {
            /* Keep showing this calendar's previous events rather than
             * dropping it until its next successful fetch - stale beats
             * missing. A failed fetch has already rolled back anything it
             * added (see fetch_one_calendar()), so nothing is duplicated.
             * Still counted as failed, so the sync is reported partial (the
             * warning icon, and a short retry). */
            int kept = event_store_copy_calendar((uint8_t)i, buf, MAX_FETCH_EVENTS, &count);
            ESP_LOGW(TAG, "[%s] fetch failed - keeping %d previous event(s)", cal->label, kept);
            if (cal->source == APP_CAL_SOURCE_ICS && ics_client_last_reply_was_not_calendar()) {
                bad_feeds++;
            }
        }
    }

    esp_http_client_cleanup(client);

    /* A cycle where every configured calendar failed (e.g. a Wi-Fi/TLS
     * blip - seen in practice hitting all of them in the same cycle, not
     * just one) is a failed refresh, not "0 events" - replacing the store
     * with an empty result here would blank out the display's
     * last-known-good data over a purely transient network hiccup that
     * the next scheduled cycle would likely recover from on its own. If
     * even one calendar came back, still publish: the calendars that
     * succeeded are fresh, and each one that failed has had its previous
     * events carried forward above, so nothing disappears. */
    s_bad_feed_only = (attempted > succeeded) && (attempted - succeeded == bad_feeds);
    if (succeeded == 0 && attempted > 0) {
        ESP_LOGW(TAG, "refresh failed: 0 of %d calendar(s) reachable - keeping last-known data", attempted);
        log_heap_state("refresh failed");
        return ESP_FAIL;
    }

    event_store_publish(count);
    event_store_mark_refreshed();

    /* Log only - not part of *out_all_ok (see the cap_skipped comment
     * above). */
    if (cap_hit_by > 0 || cap_skipped > 0) {
        ESP_LOGW(TAG, "event cap (%d) reached: %d calendar(s) cut short, %d skipped - "
                      "narrow the fetch window on the config page",
                 MAX_FETCH_EVENTS, cap_hit_by, cap_skipped);
    }

    *out_all_ok = (succeeded == attempted);
    if (!*out_all_ok) {
        ESP_LOGW(TAG, "refresh partially failed: only %d of %d calendar(s) reachable", succeeded, attempted);
    }
    ESP_LOGI(TAG, "refresh complete: %d event(s) across %d of %d calendar(s)", count, succeeded, attempted);
    log_heap_state("refresh ok");
    return ESP_OK;
}
