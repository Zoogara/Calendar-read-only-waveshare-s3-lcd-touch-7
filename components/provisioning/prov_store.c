#include "provisioning.h"
#include <string.h>
#include <stdio.h>
#include <sys/stat.h>
#include <errno.h>
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "cJSON.h"

static const char *TAG = "prov_store";
#define NVS_NAMESPACE "gcalcfg"
#define NVS_KEY_JSON  "json"

#define SD_CONFIG_FILE PROVISIONING_SD_DIR "/config.json"

static cJSON *settings_to_json(const app_settings_t *cfg)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "wifi_ssid", cfg->wifi_ssid);
    cJSON_AddStringToObject(root, "wifi_password", cfg->wifi_password);
    cJSON_AddStringToObject(root, "sa_client_email", cfg->sa_client_email);
    cJSON_AddStringToObject(root, "sa_private_key_pem", cfg->sa_private_key_pem);
    cJSON_AddStringToObject(root, "posix_tz", cfg->posix_tz);
    cJSON_AddNumberToObject(root, "refresh_interval_s", cfg->refresh_interval_s);
    cJSON_AddStringToObject(root, "ota_url", cfg->ota_url);
    cJSON_AddNumberToObject(root, "screen_timeout_s", cfg->screen_timeout_s);
    cJSON_AddNumberToObject(root, "view_start_hour", cfg->view_start_hour);
    cJSON_AddNumberToObject(root, "view_end_hour", cfg->view_end_hour);
    cJSON_AddNumberToObject(root, "clock_24h", cfg->clock_24h ? 1 : 0);
    cJSON_AddNumberToObject(root, "clock_style", cfg->clock_style);
    cJSON_AddNumberToObject(root, "fetch_past_days", cfg->fetch_past_days);
    cJSON_AddNumberToObject(root, "fetch_future_days", cfg->fetch_future_days);
    cJSON_AddNumberToObject(root, "read_later_days", cfg->read_later_days);
    cJSON_AddStringToObject(root, "config_web_password", cfg->config_web_password);
    cJSON_AddNumberToObject(root, "brightness_min_pct_x10", cfg->brightness_min_pct_x10);
    cJSON_AddNumberToObject(root, "brightness_max_lux", cfg->brightness_max_lux);
    cJSON_AddStringToObject(root, "ha_base_url", cfg->ha_base_url);
    cJSON_AddStringToObject(root, "ha_token", cfg->ha_token);
    cJSON_AddStringToObject(root, "ha_temp_entity", cfg->ha_temp_entity);
    cJSON_AddStringToObject(root, "ha_desc_entity", cfg->ha_desc_entity);
    cJSON_AddStringToObject(root, "ha_temp2_entity", cfg->ha_temp2_entity);
    cJSON_AddNumberToObject(root, "ha_temp_select", cfg->ha_temp_select);
    cJSON_AddStringToObject(root, "ha_feels_entity", cfg->ha_feels_entity);
    cJSON_AddStringToObject(root, "ha_wind_entity", cfg->ha_wind_entity);
    cJSON_AddStringToObject(root, "ha_gust_entity", cfg->ha_gust_entity);
    cJSON_AddStringToObject(root, "ha_wdir_entity", cfg->ha_wdir_entity);
    cJSON_AddStringToObject(root, "ha_wdeg_entity", cfg->ha_wdeg_entity);
    cJSON_AddStringToObject(root, "ha_rain_entity", cfg->ha_rain_entity);
    cJSON_AddStringToObject(root, "ha_pressure_entity", cfg->ha_pressure_entity);
    cJSON_AddStringToObject(root, "ha_co2_entity", cfg->ha_co2_entity);
    cJSON_AddStringToObject(root, "ha_pm25_entity", cfg->ha_pm25_entity);
    cJSON_AddStringToObject(root, "ha_aq_entity", cfg->ha_aq_entity);
    cJSON_AddStringToObject(root, "ha_co_entity", cfg->ha_co_entity);
    cJSON_AddStringToObject(root, "ha_bom_prefix", cfg->ha_bom_prefix);
    cJSON_AddStringToObject(root, "ha_fireban_prefix", cfg->ha_fireban_prefix);
    cJSON_AddStringToObject(root, "ha_warn_area", cfg->ha_warn_area);
    cJSON_AddStringToObject(root, "ha_graph_entity", cfg->ha_graph_entity);
    cJSON_AddStringToObject(root, "ha_graph2_entity", cfg->ha_graph2_entity);
    cJSON_AddStringToObject(root, "ha_hourly_entity", cfg->ha_hourly_entity);
    cJSON_AddStringToObject(root, "ha_graph_label", cfg->ha_graph_label);
    cJSON_AddStringToObject(root, "ha_graph2_label", cfg->ha_graph2_label);
    cJSON_AddStringToObject(root, "weather_place", cfg->weather_place);
    cJSON_AddStringToObject(root, "lock_pin", cfg->lock_pin);
    cJSON_AddNumberToObject(root, "lock_after_min", cfg->lock_after_min);
    cJSON_AddStringToObject(root, "log_host", cfg->log_host);
    cJSON_AddStringToObject(root, "feed1_label", cfg->feed_label[0]);
    cJSON_AddStringToObject(root, "feed1_url", cfg->feed_url[0]);
    cJSON_AddStringToObject(root, "feed2_label", cfg->feed_label[1]);
    cJSON_AddStringToObject(root, "feed2_url", cfg->feed_url[1]);

    cJSON *cals = cJSON_AddArrayToObject(root, "calendars");
    for (int i = 0; i < cfg->calendar_count; i++) {
        const app_calendar_cfg_t *c = &cfg->calendars[i];
        cJSON *jc = cJSON_CreateObject();
        cJSON_AddNumberToObject(jc, "source", (double)c->source);
        cJSON_AddStringToObject(jc, "id", c->id);
        cJSON_AddStringToObject(jc, "label", c->label);
        cJSON_AddNumberToObject(jc, "color", (double)c->color);
        cJSON_AddBoolToObject(jc, "enabled", c->enabled);
        cJSON_AddBoolToObject(jc, "daily_only", c->daily_only);
        cJSON_AddItemToArray(cals, jc);
    }
    return root;
}

static void json_to_settings(cJSON *root, app_settings_t *out)
{
    memset(out, 0, sizeof(*out));

    cJSON *j;
#define COPY_STR(field, key) \
    j = cJSON_GetObjectItemCaseSensitive(root, key); \
    if (cJSON_IsString(j) && j->valuestring) { \
        strncpy(out->field, j->valuestring, sizeof(out->field) - 1); \
    }
    COPY_STR(wifi_ssid, "wifi_ssid");
    COPY_STR(wifi_password, "wifi_password");
    COPY_STR(sa_client_email, "sa_client_email");
    COPY_STR(sa_private_key_pem, "sa_private_key_pem");
    COPY_STR(posix_tz, "posix_tz");
    COPY_STR(ota_url, "ota_url");
    COPY_STR(config_web_password, "config_web_password");
    COPY_STR(ha_base_url, "ha_base_url");
    COPY_STR(ha_token, "ha_token");
    COPY_STR(ha_temp2_entity, "ha_temp2_entity");   /* blank if absent */
    /* The entity IDs default only when the key is absent entirely (a blob
     * saved before these fields existed) - a deliberately blank
     * description entity must stay blank. */
    j = cJSON_GetObjectItemCaseSensitive(root, "ha_temp_entity");
    strncpy(out->ha_temp_entity, cJSON_IsString(j) && j->valuestring ? j->valuestring
                                                                      : APP_SETTINGS_DEFAULT_HA_TEMP_ENTITY,
            sizeof(out->ha_temp_entity) - 1);
    j = cJSON_GetObjectItemCaseSensitive(root, "ha_desc_entity");
    strncpy(out->ha_desc_entity, cJSON_IsString(j) && j->valuestring ? j->valuestring
                                                                      : APP_SETTINGS_DEFAULT_HA_DESC_ENTITY,
            sizeof(out->ha_desc_entity) - 1);
    COPY_STR(log_host, "log_host");
    COPY_STR(feed_label[0], "feed1_label");
    COPY_STR(feed_url[0], "feed1_url");
    COPY_STR(feed_label[1], "feed2_label");
    COPY_STR(feed_url[1], "feed2_url");
#undef COPY_STR

    j = cJSON_GetObjectItemCaseSensitive(root, "refresh_interval_s");
    out->refresh_interval_s = cJSON_IsNumber(j) && j->valuedouble > 0
                                   ? (uint32_t)j->valuedouble
                                   : APP_SETTINGS_DEFAULT_REFRESH_S;

    /* screen_timeout_s: unlike the fields above, 0 is a legitimate
     * configured value ("never sleep"), not something to fall back from -
     * only missing entirely (an NVS blob saved before this field existed)
     * should default. */
    j = cJSON_GetObjectItemCaseSensitive(root, "screen_timeout_s");
    out->screen_timeout_s = cJSON_IsNumber(j) ? (uint32_t)j->valuedouble : APP_SETTINGS_DEFAULT_SCREEN_TIMEOUT_S;

    j = cJSON_GetObjectItemCaseSensitive(root, "view_start_hour");
    out->view_start_hour = (cJSON_IsNumber(j) && j->valuedouble >= 0 && j->valuedouble <= 23)
                                ? (uint8_t)j->valuedouble
                                : APP_SETTINGS_DEFAULT_VIEW_START_HOUR;

    j = cJSON_GetObjectItemCaseSensitive(root, "view_end_hour");
    out->view_end_hour = (cJSON_IsNumber(j) && j->valuedouble >= 1 && j->valuedouble <= 24)
                              ? (uint8_t)j->valuedouble
                              : APP_SETTINGS_DEFAULT_VIEW_END_HOUR;

    j = cJSON_GetObjectItemCaseSensitive(root, "clock_24h");
    out->clock_24h = cJSON_IsNumber(j) && j->valuedouble != 0;     /* absent (older settings): 12-hour */
    j = cJSON_GetObjectItemCaseSensitive(root, "clock_style");
    out->clock_style = (cJSON_IsNumber(j) && j->valuedouble == 1) ? 1 : 0;   /* absent or unknown: the classic clock */

    j = cJSON_GetObjectItemCaseSensitive(root, "fetch_past_days");
    out->fetch_past_days = (cJSON_IsNumber(j) && j->valuedouble >= 0 && j->valuedouble <= 90)
                                ? (uint16_t)j->valuedouble
                                : APP_SETTINGS_DEFAULT_FETCH_PAST_DAYS;

    j = cJSON_GetObjectItemCaseSensitive(root, "fetch_future_days");
    out->fetch_future_days = (cJSON_IsNumber(j) && j->valuedouble >= 1 && j->valuedouble <= 365)
                                  ? (uint16_t)j->valuedouble
                                  : APP_SETTINGS_DEFAULT_FETCH_FUTURE_DAYS;

    /* Bounds are 105-300 (10.5%-30.0%), matching config_web.c's slider - see
     * its hint text for the measured hardware reasoning. A value outside
     * that saved by an earlier build (before this range was known) falls
     * back to the default here rather than loading something below the
     * panel's visually-useful range. */
    j = cJSON_GetObjectItemCaseSensitive(root, "brightness_min_pct_x10");
    out->brightness_min_pct_x10 = (cJSON_IsNumber(j) && j->valuedouble >= 105 && j->valuedouble <= 300)
                                       ? (uint16_t)j->valuedouble
                                       : APP_SETTINGS_DEFAULT_BRIGHTNESS_MIN_PCT_X10;

    j = cJSON_GetObjectItemCaseSensitive(root, "brightness_max_lux");
    out->brightness_max_lux = (cJSON_IsNumber(j) && j->valuedouble >= 1 && j->valuedouble <= 65535)
                                   ? (uint16_t)j->valuedouble
                                   : APP_SETTINGS_DEFAULT_BRIGHTNESS_MAX_LUX;

    /* Weather details: defaults only when the key is absent, as above. */
#define COPY_OR_DEFAULT(field, key, def) \
    j = cJSON_GetObjectItemCaseSensitive(root, key); \
    strncpy(out->field, cJSON_IsString(j) && j->valuestring ? j->valuestring : (def), \
            sizeof(out->field) - 1);
    COPY_OR_DEFAULT(ha_feels_entity, "ha_feels_entity", APP_SETTINGS_DEFAULT_HA_FEELS_ENTITY)
    COPY_OR_DEFAULT(ha_wind_entity, "ha_wind_entity", APP_SETTINGS_DEFAULT_HA_WIND_ENTITY)
    COPY_OR_DEFAULT(ha_gust_entity, "ha_gust_entity", APP_SETTINGS_DEFAULT_HA_GUST_ENTITY)
    COPY_OR_DEFAULT(ha_wdir_entity, "ha_wdir_entity", APP_SETTINGS_DEFAULT_HA_WDIR_ENTITY)
    COPY_OR_DEFAULT(ha_wdeg_entity, "ha_wdeg_entity", APP_SETTINGS_DEFAULT_HA_WDEG_ENTITY)
    COPY_OR_DEFAULT(ha_rain_entity, "ha_rain_entity", APP_SETTINGS_DEFAULT_HA_RAIN_ENTITY)
    COPY_OR_DEFAULT(ha_pressure_entity, "ha_pressure_entity", APP_SETTINGS_DEFAULT_HA_PRESSURE_ENTITY)
    COPY_OR_DEFAULT(ha_co2_entity, "ha_co2_entity", "")
    COPY_OR_DEFAULT(ha_pm25_entity, "ha_pm25_entity", "")
    COPY_OR_DEFAULT(ha_aq_entity, "ha_aq_entity", "")
    COPY_OR_DEFAULT(ha_co_entity, "ha_co_entity", "")
    COPY_OR_DEFAULT(ha_bom_prefix, "ha_bom_prefix", APP_SETTINGS_DEFAULT_HA_BOM_PREFIX)
    COPY_OR_DEFAULT(ha_warn_area, "ha_warn_area", "")
    COPY_OR_DEFAULT(ha_fireban_prefix, "ha_fireban_prefix", "")
    COPY_OR_DEFAULT(ha_graph_entity, "ha_graph_entity", "")
    COPY_OR_DEFAULT(ha_graph2_entity, "ha_graph2_entity", "")
    COPY_OR_DEFAULT(ha_hourly_entity, "ha_hourly_entity", APP_SETTINGS_DEFAULT_HA_HOURLY_ENTITY)
    COPY_OR_DEFAULT(ha_graph_label, "ha_graph_label", "")
    COPY_OR_DEFAULT(ha_graph2_label, "ha_graph2_label", APP_SETTINGS_DEFAULT_HA_GRAPH2_LABEL)
    COPY_OR_DEFAULT(weather_place, "weather_place", APP_SETTINGS_DEFAULT_WEATHER_PLACE)
#undef COPY_OR_DEFAULT

    j = cJSON_GetObjectItemCaseSensitive(root, "ha_temp_select");
    out->ha_temp_select = (cJSON_IsNumber(j) && j->valuedouble == 1) ? 1 : 0;
    /* Only a well-formed 4-digit PIN counts; anything else means no lock. */
    j = cJSON_GetObjectItemCaseSensitive(root, "lock_pin");
    if (cJSON_IsString(j) && j->valuestring && strlen(j->valuestring) == 4 &&
        strspn(j->valuestring, "0123456789") == 4) {
        memcpy(out->lock_pin, j->valuestring, 5);
    }
    j = cJSON_GetObjectItemCaseSensitive(root, "read_later_days");
    out->read_later_days = (cJSON_IsNumber(j) && j->valuedouble >= 1 && j->valuedouble <= APP_SETTINGS_MAX_READ_LATER_DAYS)
                               ? (uint16_t)j->valuedouble : APP_SETTINGS_DEFAULT_READ_LATER_DAYS;   /* absent (older settings): the default */
    j = cJSON_GetObjectItemCaseSensitive(root, "lock_after_min");
    out->lock_after_min = (cJSON_IsNumber(j) && j->valuedouble >= 0 && j->valuedouble <= 1440)
                               ? (uint16_t)j->valuedouble : 0;

    cJSON *cals = cJSON_GetObjectItemCaseSensitive(root, "calendars");
    if (cJSON_IsArray(cals)) {
        int i = 0;
        cJSON *jc;
        cJSON_ArrayForEach(jc, cals) {
            if (i >= APP_SETTINGS_MAX_CALENDARS) {
                break;
            }
            app_calendar_cfg_t *c = &out->calendars[i];
            cJSON *v;
            v = cJSON_GetObjectItemCaseSensitive(jc, "source");
            c->source = (cJSON_IsNumber(v) && (int)v->valuedouble == APP_CAL_SOURCE_ICS)
                            ? APP_CAL_SOURCE_ICS : APP_CAL_SOURCE_GOOGLE;
            v = cJSON_GetObjectItemCaseSensitive(jc, "id");
            if (cJSON_IsString(v) && v->valuestring) {
                strncpy(c->id, v->valuestring, sizeof(c->id) - 1);
            }
            v = cJSON_GetObjectItemCaseSensitive(jc, "label");
            if (cJSON_IsString(v) && v->valuestring) {
                strncpy(c->label, v->valuestring, sizeof(c->label) - 1);
            }
            v = cJSON_GetObjectItemCaseSensitive(jc, "color");
            c->color = cJSON_IsNumber(v) ? (uint32_t)v->valuedouble : 0x808080;
            v = cJSON_GetObjectItemCaseSensitive(jc, "enabled");
            c->enabled = cJSON_IsBool(v) ? cJSON_IsTrue(v) : true;
            v = cJSON_GetObjectItemCaseSensitive(jc, "daily_only");
            c->daily_only = cJSON_IsBool(v) ? cJSON_IsTrue(v) : false;
            if (c->id[0] != '\0') {
                i++;
            }
        }
        out->calendar_count = i;
    }

    out->valid = (out->wifi_ssid[0] != '\0' && out->sa_client_email[0] != '\0' &&
                  out->sa_private_key_pem[0] != '\0' && out->calendar_count > 0);
}

esp_err_t provisioning_load(app_settings_t *out)
{
    memset(out, 0, sizeof(*out));

    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &h);
    if (err != ESP_OK) {
        return ESP_ERR_NOT_FOUND;
    }

    /* Saved as a blob (see provisioning_save()); an older save is a string. */
    bool is_blob = true;
    size_t len = 0;
    err = nvs_get_blob(h, NVS_KEY_JSON, NULL, &len);
    if (err != ESP_OK) {
        is_blob = false;
        err = nvs_get_str(h, NVS_KEY_JSON, NULL, &len);
    }
    if (err != ESP_OK || len == 0) {
        nvs_close(h);
        return ESP_ERR_NOT_FOUND;
    }

    char *buf = malloc(len + 1);
    if (buf == NULL) {
        nvs_close(h);
        return ESP_ERR_NO_MEM;
    }
    err = is_blob ? nvs_get_blob(h, NVS_KEY_JSON, buf, &len) : nvs_get_str(h, NVS_KEY_JSON, buf, &len);
    buf[len] = '\0';
    nvs_close(h);
    if (err != ESP_OK) {
        free(buf);
        return err;
    }

    cJSON *root = cJSON_Parse(buf);
    free(buf);
    if (root == NULL) {
        ESP_LOGW(TAG, "stored config JSON failed to parse - treating as unset");
        return ESP_ERR_NOT_FOUND;
    }
    json_to_settings(root, out);
    cJSON_Delete(root);

    return out->valid ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t provisioning_save(const app_settings_t *cfg)
{
    cJSON *root = settings_to_json(cfg);
    char *str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (str == NULL) {
        return ESP_ERR_NO_MEM;
    }
    size_t json_len = strlen(str);

    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        free(str);
        return err;
    }
    /* A blob, not a string: nvs_set_str() refuses anything over ~4000 bytes
     * (ESP_ERR_NVS_VALUE_TOO_LONG), which the settings JSON outgrew once the
     * Home Assistant, feed and graph fields were added next to the service
     * account's private key. The terminating NUL is stored too. */
    err = nvs_set_blob(h, NVS_KEY_JSON, str, json_len + 1);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    free(str);

    /* Deliberately does NOT also call provisioning_save_sd() here: the TF
     * card is only mounted in a narrow window early in main.c's boot
     * sequence (sd_card_deinit() runs right after, to free its internal-
     * RAM/SPI-bus footprint for the rest of this boot's uptime - see that
     * comment), so by the time any real caller of this function runs
     * (the settings dialog, config_web.c, the setup portal - all well
     * after boot), the card is already unmounted and fopen() would just
     * fail silently every time. Confirmed on-device 2026-09-08: an added
     * calendar "disappeared" because this call was failing quietly on
     * every save. main.c instead refreshes the TF card backup once,
     * unconditionally, on every boot - since every save path here already
     * calls esp_restart() right after a successful save, that keeps the
     * two in sync within seconds of any real change, without mounting the
     * card again mid-session. */

    ESP_LOGI(TAG, "config %s (%u bytes, %s)", err == ESP_OK ? "saved" : "save FAILED",
             (unsigned)json_len, esp_err_to_name(err));
    return err;
}

esp_err_t provisioning_clear(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_erase_all(h);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

esp_err_t provisioning_sd_ensure_dir(void)
{
    struct stat st;
    if (stat(PROVISIONING_SD_DIR, &st) == 0) {
        if (S_ISDIR(st.st_mode)) {
            return ESP_OK;
        }
        ESP_LOGE(TAG, "%s exists but isn't a directory", PROVISIONING_SD_DIR);
        return ESP_ERR_INVALID_STATE;
    }
    if (mkdir(PROVISIONING_SD_DIR, 0775) != 0) {
        ESP_LOGE(TAG, "mkdir(%s) failed: errno=%d", PROVISIONING_SD_DIR, errno);
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "created %s on the TF card", PROVISIONING_SD_DIR);
    return ESP_OK;
}

bool provisioning_sd_config_exists(void)
{
    struct stat st;
    return stat(SD_CONFIG_FILE, &st) == 0 && S_ISREG(st.st_mode);
}

esp_err_t provisioning_load_sd(app_settings_t *out)
{
    memset(out, 0, sizeof(*out));

    FILE *f = fopen(SD_CONFIG_FILE, "r");
    if (f == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len <= 0) {
        fclose(f);
        return ESP_ERR_NOT_FOUND;
    }

    char *buf = malloc((size_t)len + 1);
    if (buf == NULL) {
        fclose(f);
        return ESP_ERR_NO_MEM;
    }
    size_t rd = fread(buf, 1, (size_t)len, f);
    fclose(f);
    buf[rd] = '\0';

    cJSON *root = cJSON_Parse(buf);
    free(buf);
    if (root == NULL) {
        ESP_LOGW(TAG, "%s failed to parse - treating as unset", SD_CONFIG_FILE);
        return ESP_ERR_NOT_FOUND;
    }
    json_to_settings(root, out);
    cJSON_Delete(root);

    return out->valid ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t provisioning_save_sd(const app_settings_t *cfg)
{
    cJSON *root = settings_to_json(cfg);
    char *str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (str == NULL) {
        return ESP_ERR_NO_MEM;
    }

    FILE *f = fopen(SD_CONFIG_FILE, "w");
    if (f == NULL) {
        ESP_LOGE(TAG, "fopen(%s, \"w\") failed: errno=%d", SD_CONFIG_FILE, errno);
        free(str);
        return ESP_FAIL;
    }
    size_t len = strlen(str);
    size_t written = fwrite(str, 1, len, f);
    fclose(f);
    free(str);

    if (written != len) {
        ESP_LOGE(TAG, "short write to %s (%d/%d bytes)", SD_CONFIG_FILE, (int)written, (int)len);
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "config backed up to %s", SD_CONFIG_FILE);
    return ESP_OK;
}

char *provisioning_settings_to_json(const app_settings_t *cfg)
{
    cJSON *root = settings_to_json(cfg);
    char *str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return str;
}

bool provisioning_settings_from_json(const char *json, app_settings_t *out)
{
    memset(out, 0, sizeof(*out));
    cJSON *root = cJSON_Parse(json);
    if (root == NULL) {
        return false;
    }
    json_to_settings(root, out);
    cJSON_Delete(root);
    return out->valid;
}
