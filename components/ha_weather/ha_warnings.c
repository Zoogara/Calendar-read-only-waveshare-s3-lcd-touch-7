/* BOM weather warnings for the clock's warning icon and its details screen (calendar_ui/ui_warnings.c): the Bureau of
 * Meteorology integration's "<ha_bom_prefix>warnings" sensor, read with one POST to Home Assistant's /api/template.
 *
 * The reply is plain delimited text rather than JSON (bulletins separated by 0x1E, fields by 0x1F: see
 * ha_warn_calc.h), parsed in place into a PSRAM copy. A warning's text can run to thousands of characters, and a JSON
 * parse would put every string in the internal RAM this display has so little of. How cancellations are read is in
 * ha_warn_calc.h. Plain http on the LAN only, like the rest of ha_weather. */
#include "ha_weather.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "ha_warnings";

#define HTTP_TIMEOUT_MS   8000
#define REFRESH_GAP_US    (5LL * 60 * 1000000)        /* warnings change slowly */
#define RETRY_GAP_US      (2LL * 60 * 1000000)
#define STALE_AFTER_US    (3LL * 3600 * 1000000)      /* an offline Home Assistant keeps the last warnings this long
                                                         (each one still ends at its own expiry time) */
#define REPLY_MAX         (HA_WARN_MAX * 3200 + 1024)
#define BODY_MAX          3072

static SemaphoreHandle_t s_lock;
static ha_warnings_t *s_warn;      /* PSRAM; NULL until the first success */
static int64_t s_ok_us = -1, s_try_us = -1;

struct resp_buf {
    char *data;
    size_t len, cap;
};

static esp_err_t on_data(esp_http_client_event_t *evt)
{
    struct resp_buf *b = evt->user_data;
    if (evt->event_id == HTTP_EVENT_ON_DATA) {
        if (b->len + evt->data_len + 1 > b->cap) {
            if (b->len + evt->data_len + 1 > REPLY_MAX) {
                return ESP_FAIL;
            }
            size_t cap = (b->len + evt->data_len + 1) * 2;
            if (cap > REPLY_MAX) {
                cap = REPLY_MAX;
            }
            char *g = heap_caps_realloc(b->data, cap, MALLOC_CAP_SPIRAM);
            if (g == NULL) {
                return ESP_FAIL;
            }
            b->data = g;
            b->cap = cap;
        }
        memcpy(b->data + b->len, evt->data, evt->data_len);
        b->len += evt->data_len;
        b->data[b->len] = '\0';
    }
    return ESP_OK;
}

/* The template. Every field is cut in Home Assistant so one long warning can't swamp the reply, and the separators
 * are the control characters 0x1E / 0x1F, which can't occur in the BOM's text. Written as separate string pieces so
 * a hex escape never runs into the character after it. A leading "?" says the sensor itself is unavailable. */
#define US "\x1f"
#define RS "\x1e"
static const char TEMPLATE_HEAD[] = "{% set p = '";
static const char TEMPLATE_BODY[] =
    "' %}{% set s = p ~ 'warnings' %}"
    "{% macro c(t, n) %}{% set t = t or '' %}{{ t[:n] }}{{ '...' if t | length > n else '' }}{% endmacro %}"
    "{% if states(s) in ['unavailable', 'unknown'] %}?{% else %}"
    "{% for w in (state_attr(s, 'warnings') or []) %}"
    "{{ w.get('id', '') }}" US "{{ w.get('type', '') }}" US
    "{{ w.get('short_title') or w.get('title') or '' }}" US "{{ w.get('sub_title', '') }}" US
    "{{ as_timestamp(w.get('issue_datetime_utc'), 0) | int }}" US
    "{{ as_timestamp(w.get('expires_datetime_utc'), 0) | int }}" US
    "{{ w.get('phase', '') }}" US
    "{{ w.get('severity_code') if w.get('severity_code') is string else (w.get('severity_code') or []) | join(',') }}" US
    "{{ w.get('enrichment_status', '') }}" US
    "{{ c(w.get('summary'), 900) }}" US "{{ c(w.get('details'), 700) }}" US
    "{{ c(w.get('safety_advice'), 700) }}" US "{{ c(w.get('next_issue'), 90) }}" US
    "{{ c(w.get('validity_period'), 90) }}" RS
    "{% endfor %}{% endif %}";

/* Appends s to out as the inside of a JSON string; false once it doesn't fit. */
static bool json_append(char *out, size_t cap, size_t *len, const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        char esc[7];
        size_t el;
        if (c == '"' || c == '\\') {
            esc[0] = '\\';
            esc[1] = (char)c;
            el = 2;
        } else if (c == '\n') {
            esc[0] = '\\';
            esc[1] = 'n';
            el = 2;
        } else if (c < 0x20) {
            el = (size_t)snprintf(esc, sizeof(esc), "\\u%04x", c);
        } else {
            esc[0] = (char)c;
            el = 1;
        }
        if (*len + el + 1 > cap) {
            return false;
        }
        memcpy(out + *len, esc, el);
        *len += el;
    }
    return true;
}

static char *build_body(const app_settings_t *cfg)
{
    char *b = heap_caps_malloc(BODY_MAX, MALLOC_CAP_SPIRAM);
    if (b == NULL) {
        return NULL;
    }
    size_t len = 0;
    static const char open[] = "{\"template\":\"";
    memcpy(b, open, sizeof(open) - 1);
    len = sizeof(open) - 1;
    bool ok = json_append(b, BODY_MAX - 3, &len, TEMPLATE_HEAD, sizeof(TEMPLATE_HEAD) - 1) &&
              json_append(b, BODY_MAX - 3, &len, cfg->ha_bom_prefix, strlen(cfg->ha_bom_prefix)) &&
              json_append(b, BODY_MAX - 3, &len, TEMPLATE_BODY, sizeof(TEMPLATE_BODY) - 1);
    if (!ok) {
        heap_caps_free(b);
        return NULL;
    }
    b[len++] = '"';
    b[len++] = '}';
    b[len] = '\0';
    return b;
}

static esp_err_t fetch(const app_settings_t *cfg, ha_warnings_t *out)
{
    char url[160];
    const char *base = cfg->ha_base_url;
    size_t base_len = strlen(base);
    while (base_len > 0 && base[base_len - 1] == '/') {
        base_len--;
    }
    bool has_scheme = strncasecmp(base, "http://", 7) == 0;
    if (strncasecmp(base, "https://", 8) == 0) {
        return ESP_ERR_NOT_SUPPORTED;   /* see ha_weather.c */
    }
    snprintf(url, sizeof(url), "%s%.*s/api/template", has_scheme ? "" : "http://", (int)base_len, base);

    char *body = build_body(cfg);
    if (body == NULL) {
        return ESP_ERR_NO_MEM;
    }
    struct resp_buf resp = { .data = heap_caps_malloc(4096, MALLOC_CAP_SPIRAM), .cap = 4096 };
    if (resp.data == NULL) {
        heap_caps_free(body);
        return ESP_ERR_NO_MEM;
    }
    resp.data[0] = '\0';

    esp_http_client_config_t hc = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = HTTP_TIMEOUT_MS,
        .event_handler = on_data,
        .user_data = &resp,
        .buffer_size = 1024,
        .buffer_size_tx = 768,
    };
    esp_http_client_handle_t client = esp_http_client_init(&hc);
    if (client == NULL) {
        heap_caps_free(body);
        heap_caps_free(resp.data);
        return ESP_ERR_NO_MEM;
    }
    char auth[APP_SETTINGS_MAX_HA_TOKEN + 16];
    snprintf(auth, sizeof(auth), "Bearer %s", cfg->ha_token);
    esp_http_client_set_header(client, "Authorization", auth);
    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_post_field(client, body, (int)strlen(body));
    esp_err_t err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    memset(auth, 0, sizeof(auth));
    heap_caps_free(body);

    if (err != ESP_OK || status != 200) {
        ESP_LOGW(TAG, "warnings: %s, HTTP %d%s", esp_err_to_name(err), status, status == 401 ? " (token rejected)" : "");
        heap_caps_free(resp.data);
        return err != ESP_OK ? err : ESP_FAIL;
    }
    size_t bytes = resp.len;
    int n = ha_warn_parse(resp.data, cfg->ha_warn_area, out);
    heap_caps_free(resp.data);
    if (n < 0) {
        ESP_LOGW(TAG, "warnings: the sensor is unavailable");
        return ESP_ERR_INVALID_RESPONSE;
    }
    int active = ha_warn_count_active(out, time(NULL), NULL);
    ESP_LOGI(TAG, "warnings: %d bulletin(s), %d active (%u bytes)", n, active, (unsigned)bytes);
    for (int i = 0; i < out->count; i++) {
        const ha_warning_t *w = &out->w[i];
        ESP_LOGI(TAG, "  %s %s: %s%s%s%s%s", w->id, w->type, w->cancelled ? "cancelled" : "in force",
                 w->cancelled_mine ? " (for my district)" : "", w->partial ? ", partly cancelled" : "",
                 w->uncertain ? ", no area details" : "", ha_warn_is_current(w, time(NULL)) ? "" : ", expired");
    }
    return ESP_OK;
}

esp_err_t ha_warnings_refresh(const app_settings_t *cfg)
{
    if (cfg->ha_base_url[0] == '\0' || cfg->ha_token[0] == '\0' || cfg->ha_bom_prefix[0] == '\0') {
        return ESP_ERR_INVALID_STATE;
    }
    int64_t now = esp_timer_get_time();
    if (s_try_us >= 0 && now - s_try_us < (s_ok_us >= s_try_us ? REFRESH_GAP_US : RETRY_GAP_US)) {
        return ESP_OK;
    }
    s_try_us = now;
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutex();
    }
    ha_warnings_t *fresh = heap_caps_malloc(sizeof(*fresh), MALLOC_CAP_SPIRAM);
    if (fresh == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = fetch(cfg, fresh);
    if (err != ESP_OK) {
        heap_caps_free(fresh);
        return err;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    ha_warnings_t *old = s_warn;
    s_warn = fresh;
    s_ok_us = esp_timer_get_time();
    xSemaphoreGive(s_lock);
    heap_caps_free(old);   /* readers hold the lock while using it */
    return ESP_OK;
}

const ha_warnings_t *ha_warnings_acquire(void)
{
    if (s_lock == NULL) {
        return NULL;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_warn == NULL || esp_timer_get_time() - s_ok_us > STALE_AFTER_US) {
        return NULL;
    }
    return s_warn;
}

void ha_warnings_release(void)
{
    if (s_lock != NULL) {
        xSemaphoreGive(s_lock);
    }
}

int ha_warnings_active(bool *urgent)
{
    int n = 0;
    const ha_warnings_t *w = ha_warnings_acquire();      /* NULL when none or stale */
    if (w != NULL) {
        n = ha_warn_count_active(w, time(NULL), urgent);
    } else if (urgent != NULL) {
        *urgent = false;
    }
    ha_warnings_release();
    return n;
}
