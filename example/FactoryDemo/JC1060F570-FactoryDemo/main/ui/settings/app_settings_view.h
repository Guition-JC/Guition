/**
 * SPDX-License-Identifier: GPL-2.0-only
 */
#pragma once

#include "lvgl.h"

#include "desktop_language.h"
#include "desktop_theme.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*app_settings_view_toast_cb_t)(const char *message);

/**
 * @brief Request a language change and UI rebuild from the desktop shell.
 * @param language Selected language.
 */
typedef void (*app_settings_view_language_cb_t)(desktop_language_t language);

/**
 * @brief Request a font change from the desktop shell.
 * @param file_name Selected font file name.
 */
typedef void (*app_settings_view_font_cb_t)(const char *file_name);
typedef bool (*app_settings_view_theme_cb_t)(desktop_theme_t theme);

/**
 * @brief Build settings while holding the LVGL adapter lock; unmount other fullscreen views first.
 * @param parent Parent LVGL object.
 * @param toast_cb Callback used to display messages.
 * @param language_cb Callback used to request a language change.
 * @param font_cb Callback used to request a font change.
 * @param theme_cb Callback used to request a theme change; returns whether accepted.
 */
void app_settings_view_build(lv_obj_t *parent,
                               app_settings_view_toast_cb_t toast_cb,
                               app_settings_view_language_cb_t language_cb,
                               app_settings_view_font_cb_t font_cb,
                               app_settings_view_theme_cb_t theme_cb);

/** Detach the standby picker and wait for its background scan to release storage. */
bool app_settings_view_prepare_close(void);

/**
 * @brief Clear page-owned widget references.
 */
void app_settings_view_destroy(void);

/**
 * @brief Refresh standby controls after external edits; caller holds the LVGL lock.
 */
void app_settings_view_refresh_standby(void);

#ifdef __cplusplus
}
#endif
