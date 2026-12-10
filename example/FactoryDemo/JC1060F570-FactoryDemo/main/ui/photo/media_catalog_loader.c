/** SPDX-License-Identifier: GPL-2.0-only */
#include "media_catalog_loader.h"

#include <stdatomic.h>

#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "photo_source.h"
#include "misc/cache/instance/lv_image_cache.h"

static EXT_RAM_BSS_ATTR media_catalog_result_t s_result;
static EXT_RAM_BSS_ATTR photo_source_list_t s_sd;
static EXT_RAM_BSS_ATTR photo_source_list_t s_builtin;
static bool s_builtin_ready;
static atomic_bool s_worker_running;

static lv_timer_t *s_timer;
static bool s_started;
static media_catalog_kind_t s_requested_kind;
static media_catalog_ready_cb_t s_ready;

static void scan_worker(void *arg)
{
    if ((media_catalog_kind_t)(uintptr_t)arg == MEDIA_CATALOG_PHOTOS) {
        photo_source_scan(PHOTO_SOURCE_SD_ROOT, &s_sd);
        if (!s_builtin_ready) {
            s_builtin_ready = photo_source_scan(PHOTO_SOURCE_BUILTIN_ROOT, &s_builtin);
        }
        const photo_catalog_source_t sources[] = {
            {PHOTO_SOURCE_SD_ROOT, PHOTO_SOURCE_SD_LV_ROOT, PHOTO_SOURCE_SD, s_sd.entries, s_sd.count},
            {PHOTO_SOURCE_BUILTIN_ROOT, PHOTO_SOURCE_BUILTIN_LV_ROOT, PHOTO_SOURCE_BUILTIN,
             s_builtin.entries, s_builtin.count},
        };
        photo_catalog_merge(sources, 2U, &s_result.photos);
    } else {
        s_result.videos.count = video_player_service_list(s_result.videos.entries,
                                                        VIDEO_PLAYER_MAX_ENTRIES);
    }
    atomic_store_explicit(&s_worker_running, false, memory_order_release);
    vTaskDelete(NULL);
}

bool media_catalog_cancel(media_catalog_ready_cb_t ready)
{
    if (ready == s_ready && s_timer != NULL) {
        lv_timer_delete(s_timer);
        s_timer = NULL;
        s_ready = NULL;
    }
    return !atomic_load_explicit(&s_worker_running, memory_order_acquire);
}

static void poll_scan(lv_timer_t *timer)
{
    (void)timer;
    // A closed view may still have a worker inside the filesystem.
    if (atomic_load_explicit(&s_worker_running, memory_order_acquire)) return;
    const media_catalog_result_t *result = &s_result;
    if (!s_started) {
        s_started = true;
        atomic_store_explicit(&s_worker_running, true, memory_order_relaxed);
        if (xTaskCreate(scan_worker, "media_scan", 4096, (void *)(uintptr_t)s_requested_kind,
                        tskIDLE_PRIORITY, NULL) == pdPASS) return;
        atomic_store_explicit(&s_worker_running, false, memory_order_release);
        result = NULL;
    }
    media_catalog_ready_cb_t ready = s_ready;
    media_catalog_cancel(ready);
    ready(result);
}

void media_catalog_load(media_catalog_kind_t kind, media_catalog_ready_cb_t ready)
{
    media_catalog_cancel(s_ready);
    s_requested_kind = kind;
    s_started = false;
    s_ready = ready;
    s_timer = lv_timer_create(poll_scan, 30, NULL);
    if (s_timer == NULL) {
        s_ready = NULL;
        ready(NULL);
    }
}

bool media_catalog_image_header(const photo_catalog_entry_t *entry, lv_image_header_t *header)
{
    // A newly inserted card may have different pixels or dimensions at the same path.
    if (entry->source == PHOTO_SOURCE_SD) lv_image_cache_drop(entry->lv_path);
    return lv_image_decoder_get_info(entry->lv_path, header) == LV_RESULT_OK &&
           header->w != 0 && header->h != 0;
}
