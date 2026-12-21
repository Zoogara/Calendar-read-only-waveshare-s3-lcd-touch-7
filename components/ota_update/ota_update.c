#include "ota_update.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_https_ota.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_app_desc.h"

static const char *TAG = "ota_update";

bool ota_update_url_is_insecure(const char *url)
{
    return url != NULL && strncasecmp(url, "https://", 8) != 0;
}

bool ota_update_http_allowed_in_build(void)
{
#ifdef CONFIG_ESP_HTTPS_OTA_ALLOW_HTTP
    return true;
#else
    return false;
#endif
}

/* One update at a time: an upload and a /ota download would share the same partition. */
static atomic_bool s_busy;
static void (*s_prepare_hook)(void);

/* With app rollback on, esp_ota_begin() refuses (ESP_ERR_OTA_ROLLBACK_INVALID_STATE)
 * while the running image is still pending verification - i.e. in the first
 * minute after a restart, before ota_update_confirm_boot_after() fires. An
 * update was asked for and this image is up and talking to us, so confirm it
 * now rather than turn the request down. */
static void confirm_running_image(void)
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    esp_ota_img_states_t st;
    if (running != NULL && esp_ota_get_state_partition(running, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY) {
        ESP_LOGI(TAG, "running image not yet confirmed - confirming it before the update");
        esp_ota_mark_app_valid_cancel_rollback();
    }
}

/* The shared download. `allow_http` is only ever true for the authenticated /ota trigger. */
static esp_err_t apply(const char *url, bool allow_http)
{
    if (url == NULL || url[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    if (ota_update_url_is_insecure(url) && !(allow_http && ota_update_http_allowed_in_build())) {
        ESP_LOGW(TAG, "refusing a plain-http update URL (%s): firmware updates need https://%s", url,
                 allow_http ? " - this is not a development build" : "");
        return ESP_ERR_NOT_SUPPORTED;
    }

    confirm_running_image();

    ESP_LOGI(TAG, "fetching update from %s", url);

    esp_http_client_config_t http_cfg = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 20000,
        /* Same reasoning as the calendar/token requests in gcal_client.c -
         * a too-small request buffer silently truncates headers rather
         * than failing cleanly. */
        .buffer_size_tx = 2048,
    };
    esp_https_ota_config_t ota_cfg = {
        .http_config = &http_cfg,
    };

    if (atomic_exchange(&s_busy, true)) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = esp_https_ota(&ota_cfg);
    if (err != ESP_OK) {
        atomic_store(&s_busy, false);   /* on success it stays set: the restart follows */
        ESP_LOGW(TAG, "OTA failed: %s", esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG, "OTA image written, ready to restart");
    return ESP_OK;
}

static void background_task(void *arg)
{
    char *url = (char *)arg;
    esp_err_t err = apply(url, true);
    free(url);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "OTA update applied, restarting");
        vTaskDelay(pdMS_TO_TICKS(1000)); /* let the log forwarder drain */
        esp_restart();
    }
    ESP_LOGW(TAG, "OTA update failed: %s", esp_err_to_name(err));
    vTaskDelete(NULL);
}

void ota_update_set_prepare_hook(void (*hook)(void))
{
    s_prepare_hook = hook;
}

struct stream_job {
    ota_update_read_fn read;
    void *ctx;
    size_t total;
    esp_err_t result;
    SemaphoreHandle_t done;
};

static esp_err_t write_stream(const struct stream_job *j)
{
    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    if (part == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    if (j->total == 0 || j->total > part->size) {
        return ESP_ERR_INVALID_SIZE;
    }
    char *buf = heap_caps_malloc(4096, MALLOC_CAP_SPIRAM);
    if (buf == NULL) {
        return ESP_ERR_NO_MEM;
    }
    confirm_running_image();
    esp_ota_handle_t ota;
    esp_err_t err = esp_ota_begin(part, OTA_WITH_SEQUENTIAL_WRITES, &ota);
    if (err != ESP_OK) {
        free(buf);
        return err;
    }
    size_t done = 0;
    while (err == ESP_OK && done < j->total) {
        size_t want = j->total - done;
        int n = j->read(j->ctx, buf, want > 4096 ? 4096 : want);
        if (n <= 0) {
            err = ESP_FAIL;
        } else {
            err = esp_ota_write(ota, buf, n);
            done += n;
        }
    }
    free(buf);
    if (err != ESP_OK) {
        esp_ota_abort(ota);
        return err;
    }
    err = esp_ota_end(ota);             /* checks the image: chip, checksum and hash */
    if (err != ESP_OK) {
        return err;
    }
    esp_app_desc_t desc;
    err = esp_ota_get_partition_description(part, &desc);
    if (err != ESP_OK) {
        return err;
    }
    if (strncmp(desc.project_name, esp_app_get_description()->project_name, sizeof(desc.project_name)) != 0) {
        return ESP_ERR_INVALID_VERSION;
    }
    ESP_LOGI(TAG, "uploaded image %s written to %s", desc.version, part->label);
    return esp_ota_set_boot_partition(part);
}

/* The upload's flash writes need a task with an internal-RAM stack. It is made once, at startup: asking
 * for one when the upload arrives failed with ESP_ERR_NO_MEM on a display whose internal RAM was in
 * small pieces. */
static SemaphoreHandle_t s_stream_go;
static struct stream_job *s_stream_job;

static void stream_task(void *arg)
{
    (void)arg;
    for (;;) {
        xSemaphoreTake(s_stream_go, portMAX_DELAY);
        struct stream_job *j = s_stream_job;
        j->result = write_stream(j);
        xSemaphoreGive(j->done);
    }
}

void ota_update_upload_init(void)
{
    if (s_stream_go != NULL) {
        return;
    }
    s_stream_go = xSemaphoreCreateBinary();
    if (s_stream_go == NULL || xTaskCreate(stream_task, "ota_upload", 6144, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "no memory for the upload task - file uploads are unavailable");
        if (s_stream_go != NULL) {
            vSemaphoreDelete(s_stream_go);
            s_stream_go = NULL;
        }
    }
}

esp_err_t ota_update_from_stream(ota_update_read_fn read, void *ctx, size_t total)
{
    if (s_stream_go == NULL) {
        return ESP_ERR_NO_MEM;
    }
    if (atomic_exchange(&s_busy, true)) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_prepare_hook != NULL) {
        s_prepare_hook();
    }
    struct stream_job job = {.read = read, .ctx = ctx, .total = total, .result = ESP_ERR_NO_MEM,
                             .done = xSemaphoreCreateBinary()};
    if (job.done != NULL) {
        s_stream_job = &job;
        xSemaphoreGive(s_stream_go);
        xSemaphoreTake(job.done, portMAX_DELAY);
        vSemaphoreDelete(job.done);
    }
    if (job.result != ESP_OK) {
        atomic_store(&s_busy, false);
        ESP_LOGW(TAG, "upload failed: %s", esp_err_to_name(job.result));
    }
    return job.result;
}

esp_err_t ota_update_start_background(const char *url)
{
    if (url == NULL || url[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    if (ota_update_url_is_insecure(url) && !ota_update_http_allowed_in_build()) {
        ESP_LOGW(TAG, "refusing a plain-http update URL: this build is https-only");
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (s_prepare_hook != NULL) {
        ESP_LOGI(TAG, "internal RAM before freeing the UI: %u free / %u largest block",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
        s_prepare_hook();      /* free what the UI holds before the task and the image check need memory */
        ESP_LOGI(TAG, "internal RAM after: %u free / %u largest block",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    }
    char *copy = strdup(url);
    if (copy == NULL) {
        return ESP_ERR_NO_MEM;
    }
    /* Internal-RAM stack on purpose - see ota_update_check_and_apply(). */
    if (xTaskCreate(background_task, "ota_bg", 8192, copy, 5, NULL) != pdPASS) {
        free(copy);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

static void confirm_boot_cb(void *arg)
{
    (void)arg;
    if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
        ESP_LOGI(TAG, "boot confirmed - this image is now the permanent one");
    }
}

void ota_update_confirm_boot_after(uint32_t seconds)
{
    static esp_timer_handle_t s_timer;
    const esp_timer_create_args_t args = {.callback = confirm_boot_cb, .name = "ota_confirm"};
    if (esp_timer_create(&args, &s_timer) == ESP_OK) {
        esp_timer_start_once(s_timer, (uint64_t)seconds * 1000000ULL);
    }
}

const char *ota_update_reset_reason(void)
{
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON:   return "power-on";
    case ESP_RST_EXT:       return "external reset";
    case ESP_RST_SW:        return "software restart";
    case ESP_RST_PANIC:     return "panic (crash)";
    case ESP_RST_INT_WDT:   return "interrupt watchdog";
    case ESP_RST_TASK_WDT:  return "task watchdog";
    case ESP_RST_WDT:       return "other watchdog";
    case ESP_RST_DEEPSLEEP: return "deep sleep wake";
    case ESP_RST_BROWNOUT:  return "brownout (supply dipped)";
    case ESP_RST_SDIO:      return "SDIO";
    default:                return "unknown";
    }
}
