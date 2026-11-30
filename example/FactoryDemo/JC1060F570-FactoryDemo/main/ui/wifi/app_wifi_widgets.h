#pragma once

#include "desktop_theme.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Shared Wi-Fi page palette. */
#define APP_WIFI_DEFAULT_CANVAS_HEX 0xDCE8F5
#define APP_WIFI_TECH_CANVAS_HEX MONITOR_SCREEN
#define APP_WIFI_C_CANVAS      DESKTOP_THEME_COLOR(APP_WIFI_DEFAULT_CANVAS_HEX, APP_WIFI_TECH_CANVAS_HEX)
#define APP_WIFI_C_SURFACE     DESKTOP_THEME_COLOR(0xF7FAFD, MONITOR_PANEL)
#define APP_WIFI_C_MUTED       DESKTOP_THEME_COLOR(0xE2ECF6, MONITOR_CONTROL)
#define APP_WIFI_C_INK         DESKTOP_THEME_COLOR(0x122033, MONITOR_TEXT)
#define APP_WIFI_C_INK_MUTED   DESKTOP_THEME_COLOR(0x53667B, 0xB6C5D6)
#define APP_WIFI_C_SYSTEM      DESKTOP_THEME_COLOR(0x101A2B, MONITOR_SCREEN)
#define APP_WIFI_C_SYSTEM_TEXT DESKTOP_THEME_COLOR(0xF8FBFF, MONITOR_TEXT)
#define APP_WIFI_C_ACCENT      DESKTOP_THEME_COLOR(0x147EFB, MONITOR_CYAN)
#define APP_WIFI_C_ACCENT_SOFT DESKTOP_THEME_COLOR(0xD9EAFF, MONITOR_CONTROL_ACTIVE)
#define APP_WIFI_C_BORDER      DESKTOP_THEME_COLOR(0xD9E0E7, MONITOR_BORDER)
#define APP_WIFI_C_DANGER      DESKTOP_THEME_COLOR(0xE05151, MONITOR_OFFLINE_COLOR)

/**
 * @brief Apply the panel background and corner radius in pixels.
 * @param object Panel to style.
 * @param color Background color.
 * @param radius Corner radius in pixels.
 */
void app_wifi_style_panel(lv_obj_t *object, lv_color_t color, int radius);
/**
 * @brief Create a wrapping label owned by parent.
 * @param parent Parent object.
 * @param text Label text.
 * @param color Text color.
 * @return Created label object.
 */
lv_obj_t *app_wifi_make_flex_label(lv_obj_t *parent, const char *text, lv_color_t color);
/**
 * @brief Create a positioned button and attach its click callback.
 * @param parent Parent object.
 * @param text Button caption.
 * @param x Horizontal position in pixels.
 * @param y Vertical position in pixels.
 * @param width Button width in pixels.
 * @param height Button height in pixels.
 * @param color Button background color.
 * @param callback Optional click callback.
 * @param user_data Context passed to the callback.
 * @return Created button object.
 */
lv_obj_t *app_wifi_make_button(lv_obj_t *parent, const char *text, int x, int y, int width, int height,
                                  lv_color_t color, lv_event_cb_t callback, void *user_data);

#ifdef __cplusplus
}
#endif
