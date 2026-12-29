#include "config_web.h"
#include "provisioning.h"
#include "ota_update.h"
#include "auth_guard.h"
#include "url_decode.h"
#include "settings_crypt.h"
#include "readlater.h"
#include "esp_app_desc.h"
#include "esp_ota_ops.h"
#include "esp_heap_caps.h"

#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <time.h>
#include "esp_log.h"
#include "esp_http_server.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_random.h"
#include "mbedtls/platform_util.h"
#include "mbedtls/base64.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "board_bsp.h"

static const char *TAG = "config_web";

static app_settings_t *s_cfg;
static httpd_handle_t s_server;

/* ---------------- tiny x-www-form-urlencoded helpers ----------------
 * Same small helpers as prov_web.c's setup portal - duplicated rather
 * than shared, since that file's are file-static and this server has a
 * different lifecycle (starts once Wi-Fi is up and runs indefinitely,
 * rather than running once before Wi-Fi exists at all) that isn't worth
 * entangling with the setup portal's. */

static void urldecode_inplace(char *s)
{
    char *w = s;
    while (*s) {
        if (*s == '+') {
            *w++ = ' ';
            s++;
        } else if (*s == '%' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2])) {
            char hex[3] = {s[1], s[2], 0};
            *w++ = (char)strtol(hex, NULL, 16);
            s += 3;
        } else {
            *w++ = *s++;
        }
    }
    *w = '\0';
}

static bool form_get(const char *body, const char *key, char *out, size_t out_sz)
{
    size_t keylen = strlen(key);
    const char *p = body;
    while (p != NULL) {
        if (strncmp(p, key, keylen) == 0 && p[keylen] == '=') {
            const char *val_start = p + keylen + 1;
            const char *amp = strchr(val_start, '&');
            size_t vlen = amp ? (size_t)(amp - val_start) : strlen(val_start);
            if (vlen >= out_sz) {
                vlen = out_sz - 1;
            }
            memcpy(out, val_start, vlen);
            out[vlen] = '\0';
            urldecode_inplace(out);
            char *src = out, *dst = out;
            while (*src) {
                if (*src == '\r') {
                    src++;
                    continue;
                }
                *dst++ = *src++;
            }
            *dst = '\0';
            return true;
        }
        p = strchr(p, '&');
        if (p) {
            p++;
        }
    }
    return false;
}

/* ---------------- auth ---------------- */

static void send_401(httpd_req_t *req)
{
    httpd_resp_set_status(req, "401 Unauthorized");
    httpd_resp_set_hdr(req, "WWW-Authenticate", "Basic realm=\"Calendar Display\"");
    httpd_resp_send(req, NULL, 0);
}

/* Failed-login throttle (see auth_guard.h): in RAM only, one for the whole device. The
 * httpd runs its handlers one at a time, so it needs no lock. */
static auth_guard_t s_guard;

static void send_429(httpd_req_t *req, uint32_t retry_after_s)
{
    char retry[12];
    snprintf(retry, sizeof(retry), "%u", (unsigned)retry_after_s);
    httpd_resp_set_status(req, "429 Too Many Requests");
    httpd_resp_set_hdr(req, "Retry-After", retry);
    httpd_resp_sendstr(req, "too many attempts - try again later\n");
}

/* Only the password half of "user:pass" is checked - any (or no)
 * username is accepted, since this device has exactly one shared
 * password, not real per-user accounts.
 *
 * Wrong passwords are throttled and compared in constant time; while locked out every
 * request gets 429, even one with the right password. A request with no credentials at
 * all (a browser's first try) just gets the 401 that makes it ask, and isn't counted. */
static bool check_auth(httpd_req_t *req)
{
    if (s_cfg->config_web_password[0] == '\0') {
        send_401(req);
        return false;
    }

    /* Monotonic: wall-clock time may not be set yet. */
    int64_t now_us = esp_timer_get_time();
    uint32_t retry_after_s = 0;
    if (auth_guard_locked(&s_guard, now_us, &retry_after_s)) {
        send_429(req, retry_after_s);
        return false;
    }

    char auth_hdr[256];
    if (httpd_req_get_hdr_value_str(req, "Authorization", auth_hdr, sizeof(auth_hdr)) != ESP_OK ||
        strncmp(auth_hdr, "Basic ", 6) != 0) {
        send_401(req);
        return false;
    }

    unsigned char decoded[192];
    size_t decoded_len = 0;
    const char *b64 = auth_hdr + 6;
    if (mbedtls_base64_decode(decoded, sizeof(decoded) - 1, &decoded_len,
                               (const unsigned char *)b64, strlen(b64)) != 0) {
        auth_guard_record_failure(&s_guard, now_us);
        send_401(req);
        return false;
    }
    decoded[decoded_len] = '\0';

    /* user-pass = userid ":" password - password may itself contain ':',
     * username may not, so split on the *first* colon only. */
    char *colon = strchr((char *)decoded, ':');
    const char *password = colon ? colon + 1 : (char *)decoded;

    switch (auth_guard_check(&s_guard, now_us, password, s_cfg->config_web_password, &retry_after_s)) {
    case AUTH_OK:
        return true;
    case AUTH_LOCKED:
        send_429(req, retry_after_s);
        return false;
    default:
        if (auth_guard_locked(&s_guard, now_us, &retry_after_s)) {
            ESP_LOGW(TAG, "config page locked for %us after repeated failed logins", (unsigned)retry_after_s);
        }
        send_401(req);
        return false;
    }
}

/* ---------------- HTML ---------------- */

static const char *HTML_HEAD =
    "<!DOCTYPE html><html><head><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width, initial-scale=1'>"
    "<title>Calendar Display Config</title><style>"
    "body{font-family:sans-serif;max-width:640px;margin:1.5em auto;padding:0 1em;color:#222}"
    "h1{font-size:1.3em}h2{font-size:1.05em;margin-top:1.6em;border-top:1px solid #ddd;padding-top:1em}"
    "label{display:block;margin-top:.8em;font-weight:600;font-size:.9em}"
    "input[type=text],input[type=password],input[type=number],textarea{width:100%;box-sizing:border-box;"
    "padding:.5em;font-size:1em;margin-top:.2em}"
    "textarea{font-family:monospace;font-size:.8em}"
    "input[type=range]{width:100%;margin-top:.4em}"
    ".range-val{color:#666;font-size:.85em}"
    ".cal-row{display:flex;gap:.5em;align-items:center;margin-top:.6em}"
    ".cal-row input[type=text]{flex:1}"
    ".hint{color:#666;font-size:.82em;margin-top:.2em}"
    ".btn-row{display:flex;gap:.8em;margin-top:1.6em}"
    "button,.btn-cancel{padding:.7em 1.4em;font-size:1em;border-radius:4px;text-decoration:none;"
    "display:inline-block;box-sizing:border-box}"
    "button{background:#1a73e8;color:#fff;border:0}"
    ".btn-cancel{background:#fff;color:#333;border:1px solid #ccc}"
    "</style></head><body>";

/* httpd_resp_sendstr_chunk() with an empty string sends a zero-length
 * chunk, which HTTP chunked encoding treats as the end of the response -
 * the page silently stops there. Use this for any value that can be blank.
 *
 * The value is HTML-escaped (& < > ' "), so a stored setting can never break
 * out of the attribute / textarea it is printed into. */
static void send_value_chunk(httpd_req_t *req, const char *value)
{
    char buf[192];
    size_t n = 0;
    for (const char *p = value; *p; p++) {
        const char *rep = NULL;
        switch (*p) {
        case '&':  rep = "&amp;";  break;
        case '<':  rep = "&lt;";   break;
        case '>':  rep = "&gt;";   break;
        case '\'': rep = "&#39;";  break;
        case '"':  rep = "&quot;"; break;
        default: break;
        }
        size_t len = rep ? strlen(rep) : 1;
        if (n + len >= sizeof(buf)) {
            buf[n] = '\0';
            httpd_resp_sendstr_chunk(req, buf);
            n = 0;
        }
        if (rep) {
            memcpy(buf + n, rep, len);
        } else {
            buf[n] = *p;
        }
        n += len;
    }
    if (n > 0) {
        buf[n] = '\0';
        httpd_resp_sendstr_chunk(req, buf);
    }
}

/* Cross-site request forgery guard for the state-changing POSTs. A browser
 * adds an Origin header to cross-origin form posts; if one is present its
 * host must be the one this page was served from. Requests without Origin
 * (curl, tools/gcal_remote.py) are not browser-driven and pass - they still
 * need the password. Returns false after sending the 403. */
static bool check_same_origin(httpd_req_t *req)
{
    char origin[160], host[96];
    if (httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof(origin)) != ESP_OK) {
        return true;
    }
    const char *o = strstr(origin, "://");
    o = o ? o + 3 : origin;
    if (httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host)) == ESP_OK &&
        strcasecmp(o, host) == 0) {
        return true;
    }
    httpd_resp_set_status(req, "403 Forbidden");
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_sendstr(req, "cross-origin request refused\n");
    return false;
}

/* Firmware update from a file: the raw .bin is the request body, so there is no multipart parsing. */
static const char *FIRMWARE_SECTION_HTML =
    "<h2>Firmware update</h2>"
    "<div class='hint'>Choose a <b>gcal_display.bin</b> file and upload it. The display installs it and "
    "restarts. Images are not signed, and this page is plain http: use a trusted network.</div>"
    "<input type='file' id='fwfile' accept='.bin' hidden>"
    "<div class='btn-row' style='margin-top:.4em;align-items:center'>"
    "<label class='btn-cancel' for='fwfile' style='margin:0;font-weight:400;cursor:pointer'>Choose file</label>"
    "<span class='hint' id='fwname'>No file chosen</span></div>"
    "<div class='btn-row'><button type='button' id='fwbtn'>Upload and install</button></div>"
    "<div class='hint' id='fwmsg'></div>"
    "<script>(function(){"
    "var f=document.getElementById('fwfile'),b=document.getElementById('fwbtn'),m=document.getElementById('fwmsg');"
    "var n=document.getElementById('fwname'),p=document.querySelector('label[for=fwfile]');"
    "var K='fwUpUntil',sending=false,locked=false,t=null;"
    "function lock(on){locked=on;b.disabled=on;f.disabled=on;if(p){p.style.opacity=on?'.5':'';p.style.pointerEvents=on?'none':'';}}"
    "function mark(ms){try{if(ms>0)sessionStorage.setItem(K,String(Date.now()+ms));else sessionStorage.removeItem(K);}catch(e){}}"
    "function free(){clearTimeout(t);lock(false);mark(0);}"
    "function later(ms,msg){clearTimeout(t);t=setTimeout(function(){free();if(msg)m.textContent=msg;},ms);}"
    "f.onchange=function(){n.textContent=f.files[0]?f.files[0].name:'No file chosen';};"
    "window.addEventListener('beforeunload',function(e){if(sending){e.preventDefault();e.returnValue='';}});"
    "var left=0;try{left=Number(sessionStorage.getItem(K))-Date.now();}catch(e){}"
    "if(left>0){lock(true);m.textContent='An upload was started from this tab and the display may still be working. Wait about '+Math.ceil(left/1000)+' seconds before trying again.';later(left,'You can upload again now.');}"
    "b.onclick=function(){"
    "if(locked)return;"
    "var file=f.files[0];if(!file){m.textContent='Choose a file first.';return;}"
    "lock(true);sending=true;mark(180000);"
    "var x=new XMLHttpRequest();x.open('POST','/upload');"
    "x.setRequestHeader('Content-Type','application/octet-stream');"
    "x.upload.onprogress=function(e){if(e.lengthComputable&&e.loaded<e.total)m.textContent='Uploading '+Math.round(100*e.loaded/e.total)+'%';};"
    "x.upload.onload=function(){m.textContent='Sent. The display is checking and installing it (up to 2 minutes). Do not reload this page or click again.';};"
    "x.onload=function(){sending=false;m.textContent=x.responseText;if(x.status==200){mark(0);}else{free();}};"
    "x.onerror=function(){sending=false;m.textContent='The connection dropped. The display may still be working - wait 30 seconds, then check it before trying again.';later(30000,'You can try again now.');};"
    "x.send(file);};"
    "})();</script>";

/* After the main form (its own forms: nested ones aren't valid HTML). The backup is an ordinary form post
 * whose reply downloads; the restore has to send a binary file plus the passphrase, so it uses fetch(). */
static const char *BACKUP_SECTION_HTML =
    "<h2>Backup and restore</h2>"
    "<div class='hint'>A backup is one file holding <b>every</b> setting - the Wi-Fi password, the service-account "
    "key, this page's password, tokens - encrypted with a passphrase you choose (AES-256-GCM; the key comes from "
    "the passphrase by PBKDF2-SHA256, 100,000 rounds). Anyone who gets the file can try passphrases on their own "
    "computer, so use a long one, and keep it somewhere safe: it cannot be recovered. The passphrase travels to the "
    "display over this page's plain-http connection, like the password you type to open it - use a trusted network.</div>"
    "<form method='POST' action='/backup'>"
    "<label>Passphrase (at least 12 characters)</label>"
    "<input type='password' name='passphrase' minlength='12' maxlength='100' required autocomplete='new-password'>"
    "<label>Passphrase again</label>"
    "<input type='password' name='passphrase2' minlength='12' maxlength='100' required autocomplete='new-password'>"
    "<div class='btn-row'><button type='submit'>Download backup</button></div></form>"
    "<label style='margin-top:1.6em'>Restore from a backup file</label>"
    "<input type='file' id='bkfile' accept='.enc' hidden>"
    "<div class='btn-row' style='margin-top:.4em;align-items:center'>"
    "<label class='btn-cancel' for='bkfile' style='margin:0;font-weight:400;cursor:pointer'>Choose file</label>"
    "<span class='hint' id='bkname'>No file chosen</span></div>"
    "<label>Its passphrase</label>"
    "<input type='password' id='bkpass' autocomplete='off'>"
    "<div class='btn-row'><button type='button' id='bkgo'>Restore &amp; restart</button></div>"
    "<div class='hint' id='bkmsg'>Restoring replaces <b>all</b> the settings on this display with the ones in the "
    "file, then restarts it. A wrong passphrase or a damaged file changes nothing.</div>"
    "<script>"
    "document.getElementById('bkfile').onchange=function(){"
    "document.getElementById('bkname').textContent=this.files[0]?this.files[0].name:'No file chosen'};"
    "document.getElementById('bkgo').onclick=async function(){"
    "var f=document.getElementById('bkfile').files[0],p=document.getElementById('bkpass').value,"
    "m=document.getElementById('bkmsg');"
    "if(!f||!p){m.textContent='Choose the file and enter its passphrase.';return}"
    "var pe=new TextEncoder().encode(p);"
    "if(pe.length>255){m.textContent='That passphrase is too long.';return}"
    "if(!confirm('Replace ALL the settings on this display with the ones in this file?'))return;"
    "var fb=new Uint8Array(await f.arrayBuffer()),b=new Uint8Array(1+pe.length+fb.length);"
    "b[0]=pe.length;b.set(pe,1);b.set(fb,1+pe.length);"
    "m.textContent='Working - this takes a few seconds...';"
    "try{var r=await fetch('/restore',{method:'POST',body:b,"
    "headers:{'Content-Type':'application/octet-stream'}});m.textContent=await r.text()}"
    "catch(e){m.textContent='The display restarted or did not answer: '+e}};"
    "</script></body></html>";

static esp_err_t root_get_handler(httpd_req_t *req)
{
    if (!check_auth(req)) {
        return ESP_OK;
    }

    httpd_resp_set_type(req, "text/html");
    httpd_resp_sendstr_chunk(req, HTML_HEAD);
    httpd_resp_sendstr_chunk(req,
        "<h1>Calendar Display config</h1>"
        "<p>Wi-Fi isn't changeable here - use the gear icon on the device "
        "(Setup) for that.</p>"
        "<form method='POST' action='/save'>"
        "<h2>Google service account</h2>"
        "<label>Service account email (client_email)</label>");
    httpd_resp_sendstr_chunk(req, "<input type='text' name='sa_client_email' value='");
    send_value_chunk(req, s_cfg->sa_client_email);
    httpd_resp_sendstr_chunk(req,
        "' required>"
        "<label>Private key (private_key field from the downloaded JSON key, "
        "including the BEGIN/END PRIVATE KEY lines)</label>"
        "<textarea name='sa_private_key_pem' rows='10' required>");
    send_value_chunk(req, s_cfg->sa_private_key_pem);
    httpd_resp_sendstr_chunk(req,
        "</textarea>"
        "<h2>Calendars</h2>"
        "<div class='hint'>\"Google\" calendars use their ID (your Gmail "
        "address for your primary calendar, or the \"Calendar ID\" from "
        "that calendar's settings page) and must be shared with the "
        "service account above. \"ICS URL\" calendars use a feed's "
        "\"Secret address in iCal format\" instead - for calendars that "
        "can't be shared with the service account at all; recurring "
        "events aren't shown yet for this source. Leave ID/URL blank to "
        "skip a row. Tick \"daily\" for a calendar that barely ever "
        "changes (a holidays feed) or a flaky host not worth hammering - "
        "it's then only fetched once a day (and at startup) instead of "
        "every refresh cycle, keeping its last-fetched events in between.</div>");

    for (int i = 0; i < APP_SETTINGS_MAX_CALENDARS; i++) {
        const app_calendar_cfg_t *c = (i < s_cfg->calendar_count) ? &s_cfg->calendars[i] : NULL;
        bool is_ics = c && c->source == APP_CAL_SOURCE_ICS;
        char row[900];
        snprintf(row, sizeof(row),
            "<div class='cal-row'>"
            "<select name='cal_source_%d' style='width:auto'>"
            "<option value='0' %s>Google</option><option value='1' %s>ICS URL</option></select>"
            "<input type='text' name='cal_id_%d' placeholder='calendar id / email / ICS URL' value='",
            i, is_ics ? "" : "selected", is_ics ? "selected" : "", i);
        httpd_resp_sendstr_chunk(req, row);
        send_value_chunk(req, c ? c->id : "");
        snprintf(row, sizeof(row),
            "'><input type='text' name='cal_label_%d' placeholder='label' style='max-width:9em' value='", i);
        httpd_resp_sendstr_chunk(req, row);
        send_value_chunk(req, c ? c->label : "");
        snprintf(row, sizeof(row),
            "'><input type='color' name='cal_color_%d' value='#%06lX'>"
            "<label style='margin:0;font-weight:400'><input type='checkbox' name='cal_enabled_%d' %s style='width:auto'> on</label>"
            "<label style='margin:0;font-weight:400'><input type='checkbox' name='cal_daily_%d' %s style='width:auto'> daily</label>"
            "</div>",
            i, (unsigned long)(c ? c->color : 0x4285F4), i, (c == NULL || c->enabled) ? "checked" : "",
            i, (c && c->daily_only) ? "checked" : "");
        httpd_resp_sendstr_chunk(req, row);
    }

    /* Own chunk, not part of other[] below - that buffer is already close
     * to full, and snprintf would silently cut off the end of the page. */
    httpd_resp_sendstr_chunk(req,
        "<h2>Home Assistant weather</h2>"
        "<div class='hint'>Shows the temperature and a short description at "
        "the top right of the ambient clock. Leave the URL blank to turn this "
        "off. Plain http:// on your local network only (e.g. "
        "http://192.168.0.10:8123) - https:// is refused, since a TLS "
        "handshake every minute would eat into the device's scarce internal "
        "RAM.</div>"
        "<label>Home Assistant URL</label>"
        "<input type='text' name='ha_base_url' placeholder='http://homeassistant.local:8123' value='");
    send_value_chunk(req, s_cfg->ha_base_url);
    httpd_resp_sendstr_chunk(req,
        "'>"
        "<label>Long-lived access token</label>"
        "<input type='password' name='ha_token' autocomplete='off' placeholder='");
    httpd_resp_sendstr_chunk(req, s_cfg->ha_token[0] ? "(saved - leave blank to keep)" : "(not set)");
    httpd_resp_sendstr_chunk(req,
        "'>"
        "<div class='hint'>Create one under your Home Assistant user profile "
        "&gt; Security. Never shown here once saved.</div>"
        "<label>Temperature sensor entity</label>"
        "<input type='text' name='ha_temp_entity' value='");
    send_value_chunk(req, s_cfg->ha_temp_entity);
    httpd_resp_sendstr_chunk(req,
        "'>"
        "<label>Second temperature sensor entity (optional)</label>"
        "<input type='text' name='ha_temp2_entity' placeholder='e.g. a local weather station or feels-like sensor' value='");
    send_value_chunk(req, s_cfg->ha_temp2_entity);
    httpd_resp_sendstr_chunk(req, "'><label>Temperature to show</label>");
    httpd_resp_sendstr_chunk(req, s_cfg->ha_temp_select == 1
        ? "<label style='margin:0;font-weight:400'><input type='radio' name='ha_temp_select' value='0' style='width:auto'> first</label>"
          "<label style='margin:0;font-weight:400'><input type='radio' name='ha_temp_select' value='1' checked style='width:auto'> second</label>"
        : "<label style='margin:0;font-weight:400'><input type='radio' name='ha_temp_select' value='0' checked style='width:auto'> first</label>"
          "<label style='margin:0;font-weight:400'><input type='radio' name='ha_temp_select' value='1' style='width:auto'> second</label>");
    httpd_resp_sendstr_chunk(req,
        "<div class='hint'>With no second sensor, the first is always shown.</div>"
        "<label>Description sensor entity (optional)</label>"
        "<input type='text' name='ha_desc_entity' value='");
    send_value_chunk(req, s_cfg->ha_desc_entity);
    httpd_resp_sendstr_chunk(req, "'>"
        "<h3>Weather details (tap the temperature on the clock)</h3>"
        "<div class='hint'>Leave a sensor blank to leave that line out.</div>");
    static const struct { const char *name, *label; size_t off; } detail_fields[] = {
        { "ha_feels_entity", "Feels-like temperature sensor", offsetof(app_settings_t, ha_feels_entity) },
        { "ha_wind_entity", "Wind speed sensor", offsetof(app_settings_t, ha_wind_entity) },
        { "ha_gust_entity", "Wind gust sensor", offsetof(app_settings_t, ha_gust_entity) },
        { "ha_wdir_entity", "Wind direction sensor (e.g. NNW)", offsetof(app_settings_t, ha_wdir_entity) },
        { "ha_wdeg_entity", "Wind direction in degrees - arrows on the wind graph (blank = no arrows)", offsetof(app_settings_t, ha_wdeg_entity) },
        { "ha_rain_entity", "Rainfall sensor", offsetof(app_settings_t, ha_rain_entity) },
        { "ha_pressure_entity", "Air pressure sensor", offsetof(app_settings_t, ha_pressure_entity) },
        { "ha_co2_entity", "Indoor air: carbon dioxide sensor (ppm)", offsetof(app_settings_t, ha_co2_entity) },
        { "ha_pm25_entity", "Indoor air: PM2.5 sensor", offsetof(app_settings_t, ha_pm25_entity) },
        { "ha_aq_entity", "Indoor air quality rating sensor (e.g. good) - poor or worse flashes an alert on the clock", offsetof(app_settings_t, ha_aq_entity) },
        { "ha_co_entity", "Carbon monoxide sensor (ppm) - above 20 ppm flashes a red alert on the clock", offsetof(app_settings_t, ha_co_entity) },
        { "ha_bom_prefix", "BOM forecast entity prefix (e.g. sensor.myplace_)", offsetof(app_settings_t, ha_bom_prefix) },
        { "ha_fireban_prefix", "Total fire ban sensor prefix (Victoria Fire Danger; e.g. sensor.north_east_total_fire_ban_) - shows a fire-off icon beside the fire danger on the clock", offsetof(app_settings_t, ha_fireban_prefix) },
        { "ha_warn_area", "Weather warnings: your forecast district, as the BOM names it in a warning (e.g. North East; several separated by commas). A warning that cancels it for this district stops counting - blank = any area in force counts", offsetof(app_settings_t, ha_warn_area) },
        { "ha_graph_entity", "Graph line 1, last 24 hours - end of the details panel (blank = the temperature sensor)", offsetof(app_settings_t, ha_graph_entity) },
        { "ha_graph2_entity", "Graph line 2 (blank = the BOM temperature, <prefix>temp)", offsetof(app_settings_t, ha_graph2_entity) },
        { "ha_hourly_entity", "Hourly forecast sensor (24 hours of datetime_N, temperature_N, condition_N, ...) - blank = no hourly strip", offsetof(app_settings_t, ha_hourly_entity) },
        { "ha_graph_label", "Graph line 1 name in the legend (blank = the sensor's own name)", offsetof(app_settings_t, ha_graph_label) },
        { "ha_graph2_label", "Graph line 2 name in the legend (blank = the sensor's own name)", offsetof(app_settings_t, ha_graph2_label) },
    };
    for (size_t i = 0; i < sizeof(detail_fields) / sizeof(detail_fields[0]); i++) {
        /* Sent in pieces: a fixed buffer cut long labels off before "value='", which showed the
         * field blank and would have saved it blank. */
        const char *head[] = {"<label>", detail_fields[i].label, "</label><input type='text' name='",
                              detail_fields[i].name, "' value='"};
        for (size_t k = 0; k < sizeof(head) / sizeof(head[0]); k++) {
            httpd_resp_sendstr_chunk(req, head[k]);
        }
        send_value_chunk(req, (const char *)s_cfg + detail_fields[i].off);
        httpd_resp_sendstr_chunk(req, "'>");
    }
    /* The forecast entities the prefix stands for, built from it in the
     * browser and updated as it's typed - so a wrong prefix is obvious. */
    httpd_resp_sendstr_chunk(req,
        "<div class='hint' id='bom_hint' style='white-space:pre-line'></div>"
        "<script>(function(){"
        "var f=document.getElementsByName('ha_bom_prefix')[0],h=document.getElementById('bom_hint');"
        "function u(){var p=f.value.trim();h.textContent=p?"
        "'Forecast entities read:\\n'+p+'short_text_0 \\u2026 _6\\n'+p+'icon_descriptor_0 \\u2026 _6\\n'"
        "+p+'temp_min_0 \\u2026 _6, '+p+'temp_max_0 \\u2026 _6\\n'"
        "+p+'rain_chance_0 \\u2026 _6, '+p+'rain_amount_range_0 \\u2026 _6\\n'"
        "+p+'extended_text_0, '+p+'extended_text_1\\n'"
        "+p+'fire_danger_0, '+p+'uv_max_index_0, '+p+'uv_category_0, '+p+'uv_end_time_0'"
        "+'\\n'+p+'warnings (with the BOM integration\\'s warning enrichment on)'"
        ":'No prefix - the forecast is left out.';}"
        "f.addEventListener('input',u);u();})();</script>");
    httpd_resp_sendstr_chunk(req,
        "<label>Location name (optional)</label>"
        "<input type='text' name='weather_place' placeholder='e.g. Port Hartley' value='");
    send_value_chunk(req, s_cfg->weather_place);
    httpd_resp_sendstr_chunk(req, "'><div class='hint'>Shown in the weather panel's heading.</div>");
    /* Own chunks, like the calendar rows - other[] below is close to full. */
    httpd_resp_sendstr_chunk(req,
        "<h2>News feeds</h2>"
        "<div class='hint'>Two RSS or Atom feeds, opened from the bottom corners of the "
        "ambient clock - headings and text only. Paste the feed's address "
        "(https:// is best: most news sites redirect plain http to it). A short label "
        "shows beside each icon. Leave the address blank to hide that icon. Refreshed about "
        "every 20 minutes; the 15 newest items are kept.</div>"
        "<label>Feed 1 (bottom left) - label</label>"
        "<input type='text' name='feed1_label' maxlength='13' placeholder='e.g. ABC' value='");
    send_value_chunk(req, s_cfg->feed_label[0]);
    httpd_resp_sendstr_chunk(req,
        "'><label>Feed 1 address</label>"
        "<input type='text' name='feed1_url' maxlength='150' placeholder='https://www.abc.net.au/news/feed/51120/rss.xml' value='");
    send_value_chunk(req, s_cfg->feed_url[0]);
    httpd_resp_sendstr_chunk(req,
        "'><label>Feed 2 (bottom right) - label</label>"
        "<input type='text' name='feed2_label' maxlength='13' placeholder='e.g. BBC' value='");
    send_value_chunk(req, s_cfg->feed_label[1]);
    httpd_resp_sendstr_chunk(req,
        "'><label>Feed 2 address</label>"
        "<input type='text' name='feed2_url' maxlength='150' placeholder='https://feeds.bbci.co.uk/news/world/rss.xml' value='");
    send_value_chunk(req, s_cfg->feed_url[1]);
    httpd_resp_sendstr_chunk(req, "'>");

    httpd_resp_sendstr_chunk(req,
        "<h2>Developer</h2>"
        "<div class='hint'>Send the device log over Wi-Fi (UDP) to a computer on your "
        "network, as well as the USB serial port - run <b>tools/gcal_remote.py logs</b> "
        "there. Enter <b>host:port</b>, e.g. 192.168.1.20:9999. Blank turns it off. The log "
        "is not encrypted. Wireless firmware updates use this page's password: "
        "<b>tools/gcal_remote.py ota</b>.</div>"
        "<label>Log destination (host:port)</label>"
        "<input type='text' name='log_host' placeholder='192.168.1.20:9999' value='");
    send_value_chunk(req, s_cfg->log_host);
    httpd_resp_sendstr_chunk(req, "'>");

    httpd_resp_sendstr_chunk(req,
        "<h2>Screen lock</h2>"
        "<div class='hint'>A 4-digit PIN needed to get from the clock back to the "
        "calendar. Lock with the padlock icon in the top bar, or automatically "
        "after a period without a touch. While locked, only the clock or "
        "screensaver shows and reminder pop-ups are held back. With no PIN set "
        "there's no lock at all.</div>"
        "<label>PIN (4 digits)</label>"
        "<input type='password' name='lock_pin' inputmode='numeric' pattern='[0-9]{4}' "
        "maxlength='4' autocomplete='new-password' placeholder='");
    httpd_resp_sendstr_chunk(req, s_cfg->lock_pin[0] ? "(set - leave blank to keep)" : "(not set)");
    httpd_resp_sendstr_chunk(req,
        "'>"
        "<label style='font-weight:400'><input type='checkbox' name='lock_clear' "
        "style='width:auto'> Remove the PIN (turns the lock off)</label>"
        "<label>Lock after this many minutes without a touch</label>");
    char lock_after[160];
    snprintf(lock_after, sizeof(lock_after),
             "<input type='number' name='lock_after_min' min='0' max='1440' value='%u'>"
             "<div class='hint'>0 = only when the padlock icon is tapped.</div>",
             (unsigned)s_cfg->lock_after_min);
    httpd_resp_sendstr_chunk(req, lock_after);

    httpd_resp_sendstr_chunk(req,
        "<h2>Other</h2>"
        "<label>Timezone (POSIX TZ string)</label>"
        "<input type='text' name='posix_tz' value='");
    send_value_chunk(req, s_cfg->posix_tz);
    char other[4900];
    snprintf(other, sizeof(other),
        "'>"
        "<div class='hint'>Find yours by searching \"POSIX TZ string &lt;your city&gt;\".</div>"
        "<label>Refresh interval (seconds)</label>"
        "<input type='number' name='refresh_interval_s' value='%u' min='60'>"
        "<label>Time format (every time shown on the display)</label>"
        "<select name='clock_24h'>"
        "<option value='0'%s>12-hour (2:35 PM)</option>"
        "<option value='1'%s>24-hour (14:35)</option>"
        "</select>"
        "<label>Ambient clock style</label>"
        "<select name='clock_style'>"
        "<option value='0'%s>Classic - big clock</option>"
        "<option value='1'%s>Clock, weather and wind compass (needs Home Assistant weather)</option>"
        "</select>"
        "<label>Screen timeout (seconds, 0 = never sleep)</label>"
        "<input type='number' name='screen_timeout_s' value='%u' min='0'>"
        "<label>Week/day view hour range (hours 0-24, whatever the time format)</label>"
        "<div class='cal-row'>"
        "<input type='number' name='view_start_hour' value='%u' min='0' max='23' style='flex:1'>"
        "<span>to</span>"
        "<input type='number' name='view_end_hour' value='%u' min='1' max='24' style='flex:1'>"
        "</div>"
        "<label>Calendar cache window (days around today)</label>"
        "<div class='cal-row'>"
        "<input type='number' name='fetch_past_days' value='%u' min='0' max='90' style='flex:1'>"
        "<span>past /</span>"
        "<input type='number' name='fetch_future_days' value='%u' min='1' max='365' style='flex:1'>"
        "<span>future</span>"
        "</div>"
        "<div class='hint'>How far back/forward each sync fetches and keeps "
        "cached - wider covers more paging without a fresh fetch, but costs "
        "more time/memory per sync. Dial back if syncs start struggling.</div>"
        "<label>Saved links are kept for (days)</label>"
        "<input type='number' name='read_later_days' value='%u' min='1' max='90'>"
        "<div class='hint'>Links saved with <b>Save for later</b> from the news feed and \"On this day\" "
        "pages expire after this many days. <a href='/links'>See the saved links</a>.</div>"
        "<h2>Display brightness (auto-dimming)</h2>"
        "<div class='hint'>A GY-30/BH1750 ambient light sensor drives the "
        "backlight automatically - these two sliders shape the curve "
        "between them. Watch the device log after changing the sensor's "
        "surroundings to see the raw/smoothed lux and chosen brightness "
        "%% while tuning.</div>"
        "<label>Minimum brightness in the dark</label>"
        "<input type='range' name='brightness_min_pct_x10' min='105' max='300' value='%u' "
        "oninput=\"this.nextElementSibling.textContent=(this.value/10).toFixed(1)+'%%'\">"
        "<span class='range-val'>%.1f%%</span>"
        "<div class='hint'>In tenths of a percent (10.5%%-30.0%%), not whole "
        "percent. Range confirmed on real hardware (2026-09-09, bisecting via "
        "a temporary test endpoint) after moving the backlight's LEDC timer "
        "to 1220Hz/14-bit (see board_bsp.c's BACKLIGHT_LEDC_FREQ_HZ comment) "
        "- at the original 5kHz/10-bit config this range had a hard driver "
        "cutoff around 1.2%% with a very short usable dimming band above it; "
        "the finer duty steps at 1220Hz/14-bit fixed the actual dimming (no "
        "more \"a bit dimmer, then nothing\"), but the *visually useful* "
        "range for this driver still starts noticeably higher than that raw "
        "cutoff.</div>"
        "<label>Room brightness where full backlight kicks in</label>"
        "<input type='range' name='brightness_max_lux' min='10' max='1000' step='10' value='%u' "
        "oninput=\"this.nextElementSibling.textContent=this.value+' lux'\">"
        "<span class='range-val'>%u lux</span>"
        "<div class='hint'>At or above this ambient light level the screen runs "
        "at 100%% brightness; below it, brightness fades toward the floor above. "
        "Typical indoor room light is roughly 100-300 lux.</div>"
        "<div class='btn-row'>"
        "<button type='submit'>Save &amp; restart</button>"
        "<a class='btn-cancel' href='/'>Cancel</a>"
        "</div>"
        "</form>",
        (unsigned)s_cfg->refresh_interval_s,
        s_cfg->clock_24h ? "" : " selected", s_cfg->clock_24h ? " selected" : "",
        s_cfg->clock_style == 1 ? "" : " selected", s_cfg->clock_style == 1 ? " selected" : "",
        (unsigned)s_cfg->screen_timeout_s, (unsigned)s_cfg->view_start_hour, (unsigned)s_cfg->view_end_hour,
        (unsigned)s_cfg->fetch_past_days, (unsigned)s_cfg->fetch_future_days,
        (unsigned)s_cfg->read_later_days,
        (unsigned)s_cfg->brightness_min_pct_x10, (double)s_cfg->brightness_min_pct_x10 / 10.0,
        (unsigned)s_cfg->brightness_max_lux, (unsigned)s_cfg->brightness_max_lux);
    httpd_resp_sendstr_chunk(req, other);
    httpd_resp_sendstr_chunk(req, FIRMWARE_SECTION_HTML);
    httpd_resp_sendstr_chunk(req, BACKUP_SECTION_HTML);

    httpd_resp_sendstr_chunk(req, NULL);
    return ESP_OK;
}

struct save_task_arg {
    app_settings_t *cfg;
    SemaphoreHandle_t done;
    esp_err_t result;
};

/* provisioning_save() ends in nvs_commit(), an actual flash write - that
 * briefly disables the flash/PSRAM cache, which only the calling task's
 * OWN (internal-RAM) stack survives. This server's httpd worker task
 * deliberately keeps its stack in PSRAM (see config_web_start() below,
 * needed so the calendar-fetch task's mbedtls/TLS work isn't starved of
 * internal RAM while this always-on second server sits idle) - so the
 * save itself has to happen on a separate, short-lived task with a
 * normal internal-RAM stack instead of inline in the httpd handler.
 * Calling it directly from the httpd task crashed with
 * "esp_task_stack_is_sane_cache_disabled" mid-write, restarting the
 * device without ever finishing the save. */
static void save_task(void *arg)
{
    struct save_task_arg *a = (struct save_task_arg *)arg;
    a->result = provisioning_save(a->cfg);
    xSemaphoreGive(a->done);
    vTaskDelete(NULL);
}

static esp_err_t save_post_handler(httpd_req_t *req)
{
    if (!check_auth(req)) {
        return ESP_OK;
    }
    if (!check_same_origin(req)) {
        return ESP_OK;
    }

    size_t total = req->content_len;
    if (total == 0 || total > 8192) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad content length");
        return ESP_FAIL;
    }
    char *body = malloc(total + 1);
    if (body == NULL) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "oom");
        return ESP_FAIL;
    }
    size_t received = 0;
    while (received < total) {
        int r = httpd_req_recv(req, body + received, total - received);
        if (r <= 0) {
            free(body);
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "recv failed");
            return ESP_FAIL;
        }
        received += r;
    }
    body[total] = '\0';

    /* Update s_cfg in place, not a fresh zeroed struct - wifi_ssid/
     * wifi_password (and config_web_password itself) aren't on this form
     * at all and must survive untouched. */
    form_get(body, "sa_client_email", s_cfg->sa_client_email, sizeof(s_cfg->sa_client_email));
    form_get(body, "sa_private_key_pem", s_cfg->sa_private_key_pem, sizeof(s_cfg->sa_private_key_pem));
    form_get(body, "posix_tz", s_cfg->posix_tz, sizeof(s_cfg->posix_tz));

    char num[16];
    if (form_get(body, "refresh_interval_s", num, sizeof(num))) {
        long v = strtol(num, NULL, 10);
        if (v >= 60) {
            s_cfg->refresh_interval_s = (uint32_t)v;
        }
    }
    if (form_get(body, "screen_timeout_s", num, sizeof(num))) {
        long v = strtol(num, NULL, 10);
        if (v >= 0) {
            s_cfg->screen_timeout_s = (uint32_t)v;
        }
    }
    if (form_get(body, "clock_24h", num, sizeof(num))) {
        s_cfg->clock_24h = (strtol(num, NULL, 10) != 0);
    }
    if (form_get(body, "clock_style", num, sizeof(num))) {
        s_cfg->clock_style = (strtol(num, NULL, 10) == 1) ? 1 : 0;
    }
    uint8_t new_start = s_cfg->view_start_hour, new_end = s_cfg->view_end_hour;
    if (form_get(body, "view_start_hour", num, sizeof(num))) {
        long v = strtol(num, NULL, 10);
        if (v >= 0 && v <= 23) {
            new_start = (uint8_t)v;
        }
    }
    if (form_get(body, "view_end_hour", num, sizeof(num))) {
        long v = strtol(num, NULL, 10);
        if (v >= 1 && v <= 24) {
            new_end = (uint8_t)v;
        }
    }
    if (new_start < new_end) {
        s_cfg->view_start_hour = new_start;
        s_cfg->view_end_hour = new_end;
    }
    if (form_get(body, "fetch_past_days", num, sizeof(num))) {
        long v = strtol(num, NULL, 10);
        if (v >= 0 && v <= 90) {
            s_cfg->fetch_past_days = (uint16_t)v;
        }
    }
    if (form_get(body, "fetch_future_days", num, sizeof(num))) {
        long v = strtol(num, NULL, 10);
        if (v >= 1 && v <= 365) {
            s_cfg->fetch_future_days = (uint16_t)v;
        }
    }
    if (form_get(body, "read_later_days", num, sizeof(num))) {
        long v = strtol(num, NULL, 10);
        if (v >= 1 && v <= APP_SETTINGS_MAX_READ_LATER_DAYS) {
            s_cfg->read_later_days = (uint16_t)v;
        }
    }
    if (form_get(body, "brightness_min_pct_x10", num, sizeof(num))) {
        long v = strtol(num, NULL, 10);
        /* 105-300 (10.5%-30.0%), matching the slider's own bounds - see
         * its hint text for why the visually-useful range sits well above
         * this panel's raw driver cutoff, not just barely above it. */
        if (v >= 105 && v <= 300) {
            s_cfg->brightness_min_pct_x10 = (uint16_t)v;
        }
    }
    if (form_get(body, "brightness_max_lux", num, sizeof(num))) {
        long v = strtol(num, NULL, 10);
        if (v >= 10 && v <= 2000) {
            s_cfg->brightness_max_lux = (uint16_t)v;
        }
    }

    form_get(body, "ha_base_url", s_cfg->ha_base_url, sizeof(s_cfg->ha_base_url));
    form_get(body, "ha_temp_entity", s_cfg->ha_temp_entity, sizeof(s_cfg->ha_temp_entity));
    form_get(body, "ha_desc_entity", s_cfg->ha_desc_entity, sizeof(s_cfg->ha_desc_entity));
    form_get(body, "ha_temp2_entity", s_cfg->ha_temp2_entity, sizeof(s_cfg->ha_temp2_entity));
    form_get(body, "ha_feels_entity", s_cfg->ha_feels_entity, sizeof(s_cfg->ha_feels_entity));
    form_get(body, "ha_wind_entity", s_cfg->ha_wind_entity, sizeof(s_cfg->ha_wind_entity));
    form_get(body, "ha_gust_entity", s_cfg->ha_gust_entity, sizeof(s_cfg->ha_gust_entity));
    form_get(body, "ha_wdir_entity", s_cfg->ha_wdir_entity, sizeof(s_cfg->ha_wdir_entity));
    form_get(body, "ha_rain_entity", s_cfg->ha_rain_entity, sizeof(s_cfg->ha_rain_entity));
    form_get(body, "ha_pressure_entity", s_cfg->ha_pressure_entity, sizeof(s_cfg->ha_pressure_entity));
    form_get(body, "ha_co2_entity", s_cfg->ha_co2_entity, sizeof(s_cfg->ha_co2_entity));
    form_get(body, "ha_pm25_entity", s_cfg->ha_pm25_entity, sizeof(s_cfg->ha_pm25_entity));
    form_get(body, "ha_aq_entity", s_cfg->ha_aq_entity, sizeof(s_cfg->ha_aq_entity));
    form_get(body, "ha_co_entity", s_cfg->ha_co_entity, sizeof(s_cfg->ha_co_entity));
    form_get(body, "ha_bom_prefix", s_cfg->ha_bom_prefix, sizeof(s_cfg->ha_bom_prefix));
    form_get(body, "ha_fireban_prefix", s_cfg->ha_fireban_prefix, sizeof(s_cfg->ha_fireban_prefix));
    form_get(body, "ha_warn_area", s_cfg->ha_warn_area, sizeof(s_cfg->ha_warn_area));
    form_get(body, "ha_graph_entity", s_cfg->ha_graph_entity, sizeof(s_cfg->ha_graph_entity));
    form_get(body, "ha_wdeg_entity", s_cfg->ha_wdeg_entity, sizeof(s_cfg->ha_wdeg_entity));
    form_get(body, "ha_graph2_entity", s_cfg->ha_graph2_entity, sizeof(s_cfg->ha_graph2_entity));
    form_get(body, "ha_hourly_entity", s_cfg->ha_hourly_entity, sizeof(s_cfg->ha_hourly_entity));
    form_get(body, "ha_graph_label", s_cfg->ha_graph_label, sizeof(s_cfg->ha_graph_label));
    form_get(body, "ha_graph2_label", s_cfg->ha_graph2_label, sizeof(s_cfg->ha_graph2_label));
    form_get(body, "weather_place", s_cfg->weather_place, sizeof(s_cfg->weather_place));
    form_get(body, "log_host", s_cfg->log_host, sizeof(s_cfg->log_host));
    form_get(body, "feed1_label", s_cfg->feed_label[0], sizeof(s_cfg->feed_label[0]));
    form_get(body, "feed1_url", s_cfg->feed_url[0], sizeof(s_cfg->feed_url[0]));
    form_get(body, "feed2_label", s_cfg->feed_label[1], sizeof(s_cfg->feed_label[1]));
    form_get(body, "feed2_url", s_cfg->feed_url[1], sizeof(s_cfg->feed_url[1]));

    char sel[4];
    if (form_get(body, "ha_temp_select", sel, sizeof(sel))) {
        s_cfg->ha_temp_select = (strcmp(sel, "1") == 0) ? 1 : 0;
    }
    /* The token is never sent back to the page, so a blank field means
     * "keep the saved one". (Blanking the URL turns the feature off.) */
    char token[APP_SETTINGS_MAX_HA_TOKEN];
    if (form_get(body, "ha_token", token, sizeof(token)) && token[0] != '\0') {
        strcpy(s_cfg->ha_token, token);
    }
    memset(token, 0, sizeof(token));
    /* Screen lock: a blank PIN box keeps the saved PIN (it's never sent
     * back to the page); the checkbox removes it. */
    char pin[8];
    if (form_get(body, "lock_clear", pin, sizeof(pin))) {
        s_cfg->lock_pin[0] = '\0';
    } else if (form_get(body, "lock_pin", pin, sizeof(pin)) && strlen(pin) == 4 &&
               strspn(pin, "0123456789") == 4) {
        memcpy(s_cfg->lock_pin, pin, 5);
    }
    if (form_get(body, "lock_after_min", num, sizeof(num))) {
        long v = strtol(num, NULL, 10);
        if (v >= 0 && v <= 1440) {
            s_cfg->lock_after_min = (uint16_t)v;
        }
    }

    app_calendar_cfg_t new_cals[APP_SETTINGS_MAX_CALENDARS];
    memset(new_cals, 0, sizeof(new_cals));
    int n = 0;
    for (int i = 0; i < APP_SETTINGS_MAX_CALENDARS; i++) {
        char key[24], id[APP_SETTINGS_MAX_CAL_ID], label[40], color[16], enabled[8], source[4], daily[8];
        snprintf(key, sizeof(key), "cal_id_%d", i);
        if (!form_get(body, key, id, sizeof(id)) || id[0] == '\0') {
            continue;
        }
        app_calendar_cfg_t *c = &new_cals[n];
        strncpy(c->id, id, sizeof(c->id) - 1);

        snprintf(key, sizeof(key), "cal_source_%d", i);
        c->source = (form_get(body, key, source, sizeof(source)) && atoi(source) == APP_CAL_SOURCE_ICS)
                        ? APP_CAL_SOURCE_ICS : APP_CAL_SOURCE_GOOGLE;

        snprintf(key, sizeof(key), "cal_label_%d", i);
        if (form_get(body, key, label, sizeof(label)) && label[0] != '\0') {
            strncpy(c->label, label, sizeof(c->label) - 1);
        } else {
            strncpy(c->label, id, sizeof(c->label) - 1);
        }

        snprintf(key, sizeof(key), "cal_color_%d", i);
        c->color = 0x808080;
        if (form_get(body, key, color, sizeof(color)) && color[0] == '#') {
            c->color = (uint32_t)strtol(color + 1, NULL, 16);
        }

        snprintf(key, sizeof(key), "cal_enabled_%d", i);
        c->enabled = form_get(body, key, enabled, sizeof(enabled));

        snprintf(key, sizeof(key), "cal_daily_%d", i);
        c->daily_only = form_get(body, key, daily, sizeof(daily));
        n++;
    }
    free(body);

    bool valid = s_cfg->sa_client_email[0] && s_cfg->sa_private_key_pem[0] && n > 0;
    if (!valid) {
        httpd_resp_set_type(req, "text/html");
        httpd_resp_sendstr(req,
            "<html><body><p>Missing required fields (service account "
            "email/key, or at least one calendar). "
            "<a href='/'>Go back</a></p></body></html>");
        return ESP_OK;
    }

    memcpy(s_cfg->calendars, new_cals, sizeof(new_cals));
    s_cfg->calendar_count = n;

    struct save_task_arg arg = {.cfg = s_cfg, .done = xSemaphoreCreateBinary(), .result = ESP_FAIL};
    xTaskCreate(save_task, "config_save", 4096, &arg, 5, NULL);
    xSemaphoreTake(arg.done, portMAX_DELAY);
    vSemaphoreDelete(arg.done);
    esp_err_t err = arg.result;

    httpd_resp_set_type(req, "text/html");
    if (err == ESP_OK) {
        httpd_resp_sendstr(req, "<html><body><p>Saved. Restarting now.</p></body></html>");
        ESP_LOGI(TAG, "config saved via web, restarting in 2s");
        vTaskDelay(pdMS_TO_TICKS(2000));
        esp_restart();
    } else {
        httpd_resp_sendstr(req, "<html><body><p>Save failed, try again.</p></body></html>");
    }
    return ESP_OK;
}

/* GET /version: which image is running, as plain text - "version v1.0-141-ga4ef516", "slot ota_1",
 * "uptime_s 37", "reset <why the chip last restarted>", "internal_free" and "internal_largest" (bytes of internal RAM), "psram_free" and "psram_largest". Same password as everything else here.
 * tools/gcal_remote.py ota reads it before and after an update to tell whether the display really
 * came back on the new image (a new image that dies early is rolled back by the bootloader without
 * any other sign - the reset line says why it restarted). */
static esp_err_t version_get_handler(httpd_req_t *req)
{
    if (!check_auth(req)) {
        return ESP_OK;
    }
    const esp_partition_t *rp = esp_ota_get_running_partition();
    char body[360];
    snprintf(body, sizeof(body), "version %s\nslot %s\nuptime_s %lld\nreset %s\ninternal_free %u\ninternal_largest %u\npsram_free %u\npsram_largest %u\n",
             esp_app_get_description()->version, rp ? rp->label : "?", (long long)(esp_timer_get_time() / 1000000),
             ota_update_reset_reason(), (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_sendstr(req, body);
    return ESP_OK;
}

/* POST /ota?url=<firmware .bin URL> - the wireless-update trigger used by
 * tools/gcal_remote.py. Same Basic-auth password as the settings page. Returns straight away:
 * the download and restart happen on their own task. */
/* POST /restart: restarts the display about a second after answering. Registered ONLY in a development
 * build (see config_web_start()): tools/gcal_remote.py ota uses it to start an update from a freshly
 * restarted display when memory is fragmented - every update that has succeeded came from a fresh heap, and
 * the ones that crashed had a largest free block of 5-7KB. Same password, lockout and same-origin check as
 * /ota; a default build has no such route at all. */
static void restart_timer_cb(void *arg)
{
    (void)arg;
    esp_restart();
}

static esp_err_t restart_post_handler(httpd_req_t *req)
{
    if (!check_auth(req)) {
        return ESP_OK;
    }
    if (!check_same_origin(req)) {
        return ESP_OK;
    }
    static esp_timer_handle_t s_timer;
    if (s_timer == NULL) {
        const esp_timer_create_args_t args = {.callback = restart_timer_cb, .name = "web_restart"};
        if (esp_timer_create(&args, &s_timer) != ESP_OK) {
            httpd_resp_set_status(req, "500 Internal Server Error");
            httpd_resp_sendstr(req, "could not schedule the restart\n");
            return ESP_OK;
        }
    }
    ESP_LOGI(TAG, "restart requested via the config web page");
    esp_timer_start_once(s_timer, 1000 * 1000);
    httpd_resp_set_status(req, "202 Accepted");
    httpd_resp_sendstr(req, "restarting\n");
    return ESP_OK;
}

static esp_err_t ota_post_handler(httpd_req_t *req)
{
    if (!check_auth(req)) {
        return ESP_OK;
    }
    if (!check_same_origin(req)) {
        return ESP_OK;
    }
    char query[300], url[256] = "";
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK) {
        httpd_query_key_value(query, "url", url, sizeof(url));
    }
    /* The query value arrives percent-encoded. */
    char decoded[256];
    if (!url_percent_decode(url, decoded, sizeof(decoded))) {
        httpd_resp_set_status(req, "400 Bad Request");
        httpd_resp_sendstr(req, "bad url: invalid percent-encoding, or too long\n");
        return ESP_OK;
    }
    const char *use = decoded;
    esp_err_t started = ota_update_start_background(use);
    if (started == ESP_ERR_NOT_SUPPORTED) {
        httpd_resp_set_status(req, "400 Bad Request");
        httpd_resp_sendstr(req, "refused: plain-http firmware URLs are only accepted by a development build "
                                "(tools/dev_build.sh); use an https:// URL\n");
        return ESP_OK;
    }
    if (started == ESP_ERR_NO_MEM) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        httpd_resp_sendstr(req, "not enough free memory just now - try again in a few seconds\n");
        return ESP_OK;
    }
    if (started != ESP_OK) {
        httpd_resp_set_status(req, "400 Bad Request");
        httpd_resp_sendstr(req, "no firmware URL given\n");
        return ESP_OK;
    }
    ESP_LOGI(TAG, "wireless update requested: %s", use);
    httpd_resp_set_status(req, "202 Accepted");
    httpd_resp_sendstr(req, "update started - the device restarts when it finishes\n");
    return ESP_OK;
}

static void restart_after_reply(void)
{
    static esp_timer_handle_t s_timer;
    const esp_timer_create_args_t args = {.callback = restart_timer_cb, .name = "upload_restart"};
    if (s_timer == NULL && esp_timer_create(&args, &s_timer) != ESP_OK) {
        return;
    }
    esp_timer_start_once(s_timer, 1500 * 1000);
}

struct upload_body {
    httpd_req_t *req;
};

static int upload_read(void *ctx, char *buf, size_t len)
{
    httpd_req_t *req = ((struct upload_body *)ctx)->req;
    for (int tries = 0; tries < 4; tries++) {
        int n = httpd_req_recv(req, buf, len);
        if (n != HTTPD_SOCK_ERR_TIMEOUT) {
            return n;
        }
    }
    return -1;
}

/* POST /upload, body = the firmware .bin - the "Firmware update" section of the settings page. */
static esp_err_t upload_post_handler(httpd_req_t *req)
{
    if (!check_auth(req)) {
        return ESP_OK;
    }
    if (!check_same_origin(req)) {
        return ESP_OK;
    }
    struct upload_body body = {.req = req};
    ESP_LOGI(TAG, "firmware upload: %u bytes", (unsigned)req->content_len);
    esp_err_t err = ota_update_from_stream(upload_read, &body, req->content_len);
    httpd_resp_set_type(req, "text/plain");
    if (err == ESP_OK) {
        httpd_resp_sendstr(req, "Installed. The display is restarting - reload this page in about a minute.\n");
        restart_after_reply();
        return ESP_OK;
    }
    char msg[120];
    if (err == ESP_ERR_INVALID_VERSION) {
        snprintf(msg, sizeof(msg), "That firmware is for a different project. Nothing was changed.\n");
    } else if (err == ESP_ERR_INVALID_SIZE) {
        snprintf(msg, sizeof(msg), "That file is empty or too big. Nothing was changed.\n");
    } else if (err == ESP_ERR_INVALID_STATE) {
        snprintf(msg, sizeof(msg), "Another update is already running.\n");
    } else {
        snprintf(msg, sizeof(msg), "Update failed (%s). The current firmware is unchanged.\n", esp_err_to_name(err));
    }
    httpd_resp_set_status(req, "400 Bad Request");
    httpd_resp_sendstr(req, msg);
    return ESP_FAIL;            /* closes the connection: any unread body goes with it */
}

/* ---------------- encrypted settings backup (POST /backup, POST /restore) ----------------
 * The format and the crypto are in settings_crypt.c (host-tested, and readable without the display with
 * tools/gcal_settings.py). What is here is the plumbing: the work runs on a short-lived task with an
 * internal-RAM stack - the same reason as save_task() above, and restoring ends in a flash write too -
 * and the buffers (the settings JSON, the file) are in PSRAM so as not to ask internal RAM for contiguous
 * blocks it hasn't got. A backup holds every secret the display has; the plain JSON is wiped after use. */

#define BACKUP_FORM_MAX     1024      /* the passphrase form */
#define RESTORE_BODY_MAX    24576     /* passphrase + file; the settings JSON is a few KB */
#define BACKUP_TASK_STACK   6144

enum job_stage { JOB_OK = 0, JOB_NOMEM, JOB_BAD_CONFIG, JOB_SAVE_FAILED };

struct crypt_job {
    bool restore;
    const char *pass;
    const uint8_t *in;          /* restore: the encrypted file */
    size_t in_len;
    uint8_t *out;               /* backup: the file produced (PSRAM; the caller frees it) */
    size_t out_len;
    setcrypt_err_t err;
    enum job_stage stage;
    SemaphoreHandle_t done;
};

static void *big_alloc(size_t n)
{
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : malloc(n);
}

static void wipe(void *p, size_t n)
{
    mbedtls_platform_zeroize(p, n);
}

static void crypt_yield(void)
{
    vTaskDelay(1);      /* lets the idle task (and its watchdog) run during the key derivation */
}

static void crypt_task(void *arg)
{
    struct crypt_job *job = (struct crypt_job *)arg;
    job->stage = JOB_OK;
    settings_crypt_set_yield(crypt_yield);

    if (!job->restore) {
        char *json = provisioning_settings_to_json(s_cfg);
        if (json == NULL) {
            job->stage = JOB_NOMEM;
        } else {
            size_t jl = strlen(json);
            job->out = big_alloc(jl + SETCRYPT_OVERHEAD);
            if (job->out == NULL) {
                job->stage = JOB_NOMEM;
            } else {
                uint8_t salt[SETCRYPT_SALT_LEN], nonce[SETCRYPT_NONCE_LEN];
                esp_fill_random(salt, sizeof(salt));
                esp_fill_random(nonce, sizeof(nonce));
                job->err = settings_crypt_encrypt(job->pass, (const uint8_t *)json, jl, SETCRYPT_ITERATIONS, salt,
                                                  nonce, job->out, jl + SETCRYPT_OVERHEAD, &job->out_len);
                if (job->err != SETCRYPT_OK) {
                    free(job->out);
                    job->out = NULL;
                }
            }
            wipe(json, jl);
            free(json);
        }
    } else {
        uint8_t *plain = big_alloc(job->in_len);
        app_settings_t *tmp = big_alloc(sizeof(*tmp));
        if (plain == NULL || tmp == NULL) {
            job->stage = JOB_NOMEM;
        } else {
            size_t pl = 0;
            job->err = settings_crypt_decrypt(job->pass, job->in, job->in_len, plain, job->in_len, &pl);
            if (job->err == SETCRYPT_OK) {
                plain[pl] = '\0';       /* in_len is pl + 56, so there is room */
                if (!provisioning_settings_from_json((const char *)plain, tmp)) {
                    job->stage = JOB_BAD_CONFIG;
                } else if (provisioning_save(tmp) != ESP_OK) {
                    job->stage = JOB_SAVE_FAILED;
                }
            }
        }
        if (plain) {
            wipe(plain, job->in_len);
            free(plain);
        }
        if (tmp) {
            wipe(tmp, sizeof(*tmp));
            free(tmp);
        }
    }
    xSemaphoreGive(job->done);
    vTaskDelete(NULL);
}

/* Runs a job on its own task and waits. False if the task couldn't be made (internal RAM). */
static bool run_crypt_job(struct crypt_job *job)
{
    job->done = xSemaphoreCreateBinary();
    if (job->done == NULL) {
        return false;
    }
    bool ok = xTaskCreate(crypt_task, "settings_crypt", BACKUP_TASK_STACK, job, 5, NULL) == pdPASS;
    if (ok) {
        xSemaphoreTake(job->done, portMAX_DELAY);
    }
    vSemaphoreDelete(job->done);
    return ok;
}

static esp_err_t text_reply(httpd_req_t *req, const char *status, const char *msg)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_sendstr(req, msg);
    return ESP_OK;
}

/* Reads the whole request body into a PSRAM buffer (NUL-terminated, *len bytes). NULL after sending the
 * error reply if it is empty, too big, or can't be read. */
static uint8_t *recv_body(httpd_req_t *req, size_t max, size_t *len)
{
    size_t total = req->content_len;
    if (total == 0 || total > max) {
        text_reply(req, "400 Bad Request", "bad content length\n");
        return NULL;
    }
    uint8_t *body = big_alloc(total + 1);
    if (body == NULL) {
        text_reply(req, "503 Service Unavailable", "not enough free memory just now - try again\n");
        return NULL;
    }
    size_t got = 0;
    while (got < total) {
        int r = httpd_req_recv(req, (char *)body + got, total - got);
        if (r <= 0) {
            wipe(body, total);
            free(body);
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "recv failed");
            return NULL;
        }
        got += r;
    }
    body[total] = '\0';
    *len = total;
    return body;
}

static esp_err_t backup_post_handler(httpd_req_t *req)
{
    if (!check_auth(req) || !check_same_origin(req)) {
        return ESP_OK;
    }
    size_t n = 0;
    uint8_t *body = recv_body(req, BACKUP_FORM_MAX, &n);
    if (body == NULL) {
        return ESP_OK;
    }
    char pass[128] = "", again[128] = "";
    form_get((const char *)body, "passphrase", pass, sizeof(pass));
    form_get((const char *)body, "passphrase2", again, sizeof(again));
    wipe(body, n);
    free(body);

    esp_err_t rc = ESP_OK;
    if (strlen(pass) < SETCRYPT_MIN_PASSPHRASE) {
        rc = text_reply(req, "400 Bad Request", "the passphrase must be at least 12 characters\n");
    } else if (strcmp(pass, again) != 0) {
        rc = text_reply(req, "400 Bad Request", "the two passphrases are different - go back and try again\n");
    } else {
        struct crypt_job job = {.restore = false, .pass = pass};
        if (!run_crypt_job(&job)) {
            rc = text_reply(req, "503 Service Unavailable", "not enough free memory just now - try again in a few seconds\n");
        } else if (job.out == NULL) {
            rc = text_reply(req, "500 Internal Server Error", "could not make the backup (out of memory)\n");
        } else {
            httpd_resp_set_type(req, "application/octet-stream");
            httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=\"gcal-settings.enc\"");
            httpd_resp_set_hdr(req, "Cache-Control", "no-store");
            rc = httpd_resp_send(req, (const char *)job.out, job.out_len);
            free(job.out);
            ESP_LOGI(TAG, "settings backup downloaded (%u bytes)", (unsigned)job.out_len);
        }
    }
    wipe(pass, sizeof(pass));
    wipe(again, sizeof(again));
    return rc;
}

/* The body is one byte of passphrase length, the passphrase, then the file - so the passphrase is in
 * neither the URL nor a header, and one request carries both. */
static esp_err_t restore_post_handler(httpd_req_t *req)
{
    if (!check_auth(req) || !check_same_origin(req)) {
        return ESP_OK;
    }
    size_t n = 0;
    uint8_t *body = recv_body(req, RESTORE_BODY_MAX, &n);
    if (body == NULL) {
        return ESP_OK;
    }
    size_t plen = body[0];
    if (plen == 0 || 1 + plen + SETCRYPT_OVERHEAD > n) {
        wipe(body, n);
        free(body);
        return text_reply(req, "400 Bad Request", "that doesn't look like a settings backup\n");
    }
    char pass[256];
    memcpy(pass, body + 1, plen);
    pass[plen] = '\0';

    struct crypt_job job = {.restore = true, .pass = pass, .in = body + 1 + plen, .in_len = n - 1 - plen};
    esp_err_t rc;
    if (!run_crypt_job(&job)) {
        rc = text_reply(req, "503 Service Unavailable", "not enough free memory just now - try again in a few seconds\n");
    } else if (job.stage == JOB_NOMEM) {
        rc = text_reply(req, "503 Service Unavailable", "not enough free memory just now - try again in a few seconds\n");
    } else if (job.err == SETCRYPT_ERR_FORMAT) {
        rc = text_reply(req, "400 Bad Request", "that isn't a settings backup from this display (or it is from a newer version)\n");
    } else if (job.err == SETCRYPT_ERR_AUTH) {
        rc = text_reply(req, "400 Bad Request", "wrong passphrase, or the file is damaged - nothing was changed\n");
    } else if (job.err != SETCRYPT_OK) {
        rc = text_reply(req, "500 Internal Server Error", "could not read the backup - nothing was changed\n");
    } else if (job.stage == JOB_BAD_CONFIG) {
        rc = text_reply(req, "400 Bad Request", "the backup doesn't hold a usable configuration - nothing was changed\n");
    } else if (job.stage == JOB_SAVE_FAILED) {
        rc = text_reply(req, "500 Internal Server Error", "could not save the settings - nothing was changed\n");
    } else {
        ESP_LOGI(TAG, "settings restored from a backup, restarting in 2s");
        rc = text_reply(req, "200 OK", "Restored. The display is restarting now - reload this page in a minute.\n");
        wipe(pass, sizeof(pass));
        wipe(body, n);
        free(body);
        vTaskDelay(pdMS_TO_TICKS(2000));
        esp_restart();
        return rc;
    }
    wipe(pass, sizeof(pass));
    wipe(body, n);
    free(body);
    return rc;
}

/* ---------------- saved links (GET /links, POST /links/remove, POST /links/clear) ----------------
 * The read-later list (components/readlater): links saved with "Save for later" on the display, each kept for
 * read_later_days. Titles and addresses come from news feeds and Wikipedia, so they are treated as untrusted: only
 * addresses link_url_ok() accepts are ever printed as a link (nothing like javascript:), and everything is
 * HTML-escaped. Removing needs the entry's saved time as well as its position, so a page left open can't delete the
 * wrong link after the list has changed. */

static void send_link_age(httpd_req_t *req, const rl_link_t *k, uint32_t now, int keep_days)
{
    char line[160];
    const char *host = strstr(k->url, "://");
    host = host ? host + 3 : k->url;
    size_t hl = strcspn(host, "/?#:");
    char hostbuf[64];
    snprintf(hostbuf, sizeof(hostbuf), "%.*s", (int)(hl < sizeof(hostbuf) - 1 ? hl : sizeof(hostbuf) - 1), host);
    int left = rl_days_left(k, now, keep_days);
    if (k->saved == 0 || now < RL_MIN_VALID_TIME) {
        snprintf(line, sizeof(line), "<div class='hint'>%s &middot; saved before the clock was set</div>", hostbuf);
    } else {
        uint32_t age = now > k->saved ? (now - k->saved) / 86400u : 0;
        char when[32];
        if (age == 0) {
            snprintf(when, sizeof(when), "today");
        } else {
            snprintf(when, sizeof(when), "%u day%s ago", (unsigned)age, age == 1 ? "" : "s");
        }
        snprintf(line, sizeof(line), "<div class='hint'>%s &middot; saved %s &middot; %d day%s left</div>", hostbuf, when,
                 left, left == 1 ? "" : "s");
    }
    httpd_resp_sendstr_chunk(req, line);
}

static esp_err_t links_get_handler(httpd_req_t *req)
{
    if (!check_auth(req)) {
        return ESP_OK;
    }
    rl_list_t *l = big_alloc(sizeof(*l));
    if (l == NULL) {
        return text_reply(req, "503 Service Unavailable", "not enough free memory just now - try again\n");
    }
    int keep = s_cfg->read_later_days ? s_cfg->read_later_days : APP_SETTINGS_DEFAULT_READ_LATER_DAYS;
    int n = readlater_copy(l, (uint16_t)keep);
    time_t t = time(NULL);
    uint32_t now = t > 0 ? (uint32_t)t : 0;

    httpd_resp_set_type(req, "text/html");
    httpd_resp_sendstr_chunk(req, HTML_HEAD);
    char head[320];
    snprintf(head, sizeof(head),
        "<h1>Saved links</h1>"
        "<p>Links saved with <b>Save for later</b> on the display's news feed and \"On this day\" pages. Each is kept for "
        "%d day%s (change that under <a href='/'>settings</a>), up to %d links.</p>",
        keep, keep == 1 ? "" : "s", RL_MAX);
    httpd_resp_sendstr_chunk(req, head);
    if (n == 0) {
        httpd_resp_sendstr_chunk(req, "<p>Nothing saved at the moment.</p>");
    }
    for (int i = 0; i < n; i++) {
        const rl_link_t *k = &l->items[i];
        if (!link_url_ok(k->url)) {
            continue;                                   /* never print a link that isn't a plain web address */
        }
        httpd_resp_sendstr_chunk(req, "<div style='margin:1em 0;padding-bottom:.8em;border-bottom:1px solid #ddd'>"
                                      "<a href='");
        send_value_chunk(req, k->url);
        httpd_resp_sendstr_chunk(req, "' target='_blank' rel='noopener noreferrer'>");
        send_value_chunk(req, k->title);
        httpd_resp_sendstr_chunk(req, "</a>");
        send_link_age(req, k, now, keep);
        char form[300];
        snprintf(form, sizeof(form),
            "<form method='POST' action='/links/remove' style='margin-top:.4em'>"
            "<input type='hidden' name='i' value='%d'><input type='hidden' name='t' value='%u'>"
            "<button type='submit' style='padding:.3em .9em;font-size:.85em'>Remove</button></form></div>",
            i, (unsigned)k->saved);
        httpd_resp_sendstr_chunk(req, form);
    }
    if (n > 0) {
        httpd_resp_sendstr_chunk(req,
            "<form method='POST' action='/links/clear' onsubmit=\"return confirm('Remove all saved links?')\">"
            "<button type='submit' style='background:#d93025'>Clear all</button></form>");
    }
    httpd_resp_sendstr_chunk(req, "<p><a href='/'>Back to settings</a></p></body></html>");
    httpd_resp_sendstr_chunk(req, NULL);
    free(l);
    return ESP_OK;
}

static esp_err_t links_redirect(httpd_req_t *req)
{
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/links");
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t links_remove_handler(httpd_req_t *req)
{
    if (!check_auth(req) || !check_same_origin(req)) {
        return ESP_OK;
    }
    size_t n = 0;
    uint8_t *body = recv_body(req, 256, &n);
    if (body == NULL) {
        return ESP_OK;
    }
    char idx[16] = "", saved[16] = "";
    form_get((const char *)body, "i", idx, sizeof(idx));
    form_get((const char *)body, "t", saved, sizeof(saved));
    free(body);
    char *e1 = NULL, *e2 = NULL;
    long i = strtol(idx, &e1, 10);
    unsigned long t = strtoul(saved, &e2, 10);
    if (idx[0] == '\0' || saved[0] == '\0' || *e1 != '\0' || *e2 != '\0') {
        return text_reply(req, "400 Bad Request", "bad request\n");
    }
    readlater_remove((int)i, (uint32_t)t, s_cfg->read_later_days);
    return links_redirect(req);
}

static esp_err_t links_clear_handler(httpd_req_t *req)
{
    if (!check_auth(req) || !check_same_origin(req)) {
        return ESP_OK;
    }
    readlater_clear();
    return links_redirect(req);
}

void config_web_start(app_settings_t *cfg)
{
    if (s_server != NULL) {
        return;
    }
    if (cfg->config_web_password[0] == '\0') {
        ESP_LOGI(TAG, "no config web password set - not starting (set one from the "
                      "gear icon -> Display Settings to enable)");
        return;
    }
    s_cfg = cfg;
    ota_update_upload_init();

    httpd_config_t http_cfg = HTTPD_DEFAULT_CONFIG();
    http_cfg.stack_size = 8192;
    http_cfg.max_uri_handlers = 12;
    /* This always-on second HTTP server task sits idle almost all the
     * time, so keep its stack off internal RAM - it otherwise competes
     * with the calendar-fetch task's mbedtls/TLS work for the same small
     * pool (see gcal_client.c's log_heap_state() comment for how that
     * fragmentation broke certificate verification once before, with
     * mDNS as the other tenant). The one place that would be unsafe -
     * the /save handler's actual flash write - is deliberately NOT run on
     * this task; see save_task() above for why and how it's kept on a
     * separate internal-RAM task instead. */
    http_cfg.task_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;

    if (httpd_start(&s_server, &http_cfg) != ESP_OK) {
        ESP_LOGW(TAG, "failed to start config web server");
        s_server = NULL;
        return;
    }

    httpd_uri_t root_uri = {.uri = "/", .method = HTTP_GET, .handler = root_get_handler};
    httpd_uri_t save_uri = {.uri = "/save", .method = HTTP_POST, .handler = save_post_handler};
    httpd_register_uri_handler(s_server, &root_uri);
    httpd_register_uri_handler(s_server, &save_uri);
    httpd_uri_t ota_uri = {.uri = "/ota", .method = HTTP_POST, .handler = ota_post_handler};
    httpd_register_uri_handler(s_server, &ota_uri);
    httpd_uri_t upload_uri = {.uri = "/upload", .method = HTTP_POST, .handler = upload_post_handler};
    httpd_register_uri_handler(s_server, &upload_uri);
    httpd_uri_t version_uri = {.uri = "/version", .method = HTTP_GET, .handler = version_get_handler};
    httpd_register_uri_handler(s_server, &version_uri);
    httpd_uri_t backup_uri = {.uri = "/backup", .method = HTTP_POST, .handler = backup_post_handler};
    httpd_register_uri_handler(s_server, &backup_uri);
    httpd_uri_t restore_uri = {.uri = "/restore", .method = HTTP_POST, .handler = restore_post_handler};
    httpd_register_uri_handler(s_server, &restore_uri);
    httpd_uri_t links_uri = {.uri = "/links", .method = HTTP_GET, .handler = links_get_handler};
    httpd_register_uri_handler(s_server, &links_uri);
    httpd_uri_t links_remove_uri = {.uri = "/links/remove", .method = HTTP_POST, .handler = links_remove_handler};
    httpd_register_uri_handler(s_server, &links_remove_uri);
    httpd_uri_t links_clear_uri = {.uri = "/links/clear", .method = HTTP_POST, .handler = links_clear_handler};
    httpd_register_uri_handler(s_server, &links_clear_uri);
    if (ota_update_http_allowed_in_build()) {         /* a development build only */
        httpd_uri_t restart_uri = {.uri = "/restart", .method = HTTP_POST, .handler = restart_post_handler};
        httpd_register_uri_handler(s_server, &restart_uri);
    }

    ESP_LOGI(TAG, "config web server up");
}
