#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* True if `url` is a plain http:// address (anything not https://). */
bool ota_update_url_is_insecure(const char *url);

/* True only in a development build (sdkconfig.dev, built with tools/dev_build.sh), which
 * can accept a plain-http firmware URL - and then only from ota_update_start_background(),
 * i.e. the authenticated /ota trigger. The default build is https-only everywhere. */
bool ota_update_http_allowed_in_build(void);

/* Reads up to `len` bytes of an uploaded image into `buf`. Returns the count, or <= 0 if the upload broke off. */
typedef int (*ota_update_read_fn)(void *ctx, char *buf, size_t len);

/* Creates the task that ota_update_from_stream() uses. Call once, early, while internal RAM is plentiful. */
void ota_update_upload_init(void);

/* Writes a firmware image of `total` bytes, pulled through `read`, to the inactive OTA partition and
 * makes it the boot image; the caller restarts. Blocks until done. The flash writes happen on an
 * internal-RAM-stack task, so it may be called from a task with a PSRAM stack; `read` runs on that task.
 * ESP_ERR_INVALID_SIZE: empty or larger than the partition. ESP_ERR_INVALID_VERSION: a valid image,
 * but of a different project. ESP_ERR_INVALID_STATE: another update is running. */
esp_err_t ota_update_from_stream(ota_update_read_fn read, void *ctx, size_t total);

/* Runs the update on its own internal-RAM-stack task and restarts into the new image on
 * success; returns at once (ESP_OK once the task is started). `url` is copied. Used by the
 * config web server's /ota endpoint, so a build can be pushed without touching the device.
 * Plain http:// is accepted here - and only here - in a development build; returns
 * ESP_ERR_NOT_SUPPORTED for an http:// URL otherwise, and ESP_ERR_NO_MEM when there isn't
 * room for the task right now (the caller can retry). */
esp_err_t ota_update_start_background(const char *url);

/* With app rollback enabled, a freshly updated image only stays the boot
 * image once it's marked valid - otherwise the bootloader reverts to the
 * previous one on the next reset. Marks it valid `seconds` after this call,
 * so an image that crashes during start-up (or hangs the display for good)
 * rolls itself back, while a power cycle later with Wi-Fi down doesn't. */
void ota_update_confirm_boot_after(uint32_t seconds);

/* A function to call just before a wireless update starts, to free memory: the UI registers one that
 * releases the calendar view and closes panels (see calendar_ui_free_memory_for_update()). An update needs
 * contiguous internal RAM for its task and for verifying the new image, and two updates sent to a display
 * showing a busy view crashed in that verification with the largest free block down at 5-7KB; sent to a
 * freshly restarted display (20KB) they went through. ota_update can't call the UI itself (the UI depends on
 * this component), hence the hook. */
void ota_update_set_prepare_hook(void (*hook)(void));

/* Why the chip last restarted, in words: "power-on", "software restart", "panic (crash)",
 * "interrupt watchdog", "task watchdog", "brownout (supply dipped)", ... For the boot log and /version:
 * a new image that dies shortly after boot is rolled back with no other trace. */
const char *ota_update_reset_reason(void);

#ifdef __cplusplus
}
#endif
