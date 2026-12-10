/** SPDX-License-Identifier: GPL-2.0-only */
#pragma once

#include "lvgl.h"
#include "photo_catalog.h"
#include "video_player_service.h"

typedef union {
    photo_catalog_t photos;
    struct {
        video_player_catalog_entry_t entries[VIDEO_PLAYER_MAX_ENTRIES];
        size_t count;
    } videos;
} media_catalog_result_t;

/** The result belongs to the loader and is valid only during this LVGL callback. */
typedef void (*media_catalog_ready_cb_t)(const media_catalog_result_t *result);

typedef enum {
    MEDIA_CATALOG_PHOTOS,
    MEDIA_CATALOG_VIDEOS,
} media_catalog_kind_t;

/** Only the foreground gallery or standby picker can request a catalog. */
void media_catalog_load(media_catalog_kind_t kind, media_catalog_ready_cb_t ready);
/** Detach the callback and report whether the worker has released its files. */
bool media_catalog_cancel(media_catalog_ready_cb_t ready);

/** Called on the LVGL thread. Successful built-in image headers are immutable. */
bool media_catalog_image_header(const photo_catalog_entry_t *entry, lv_image_header_t *header);
