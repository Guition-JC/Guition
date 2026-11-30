#pragma once

#include "esp_err.h"
#include "lvgl.h"
#include "monitor_theme.h"

typedef enum {
    DESKTOP_THEME_DEFAULT = 0,
    DESKTOP_THEME_TECH_STYLE = 1,
} desktop_theme_t;

#ifdef __cplusplus
extern "C" {
#endif

/** Restore the saved appearance after NVS has been initialized. */
void desktop_theme_init(void);
desktop_theme_t desktop_theme_get(void);
/** Persist and publish a new theme after the active app has closed. */
esp_err_t desktop_theme_select(desktop_theme_t theme);

#ifdef __cplusplus
}
#endif

#define DESKTOP_THEME_TECH (desktop_theme_get() == DESKTOP_THEME_TECH_STYLE)
#define DESKTOP_THEME_VALUE(default_value, tech_value) \
    (DESKTOP_THEME_TECH ? (tech_value) : (default_value))

#define DESKTOP_THEME_COLOR(default_hex, tech_hex) \
    lv_color_hex(DESKTOP_THEME_VALUE(default_hex, tech_hex))

static inline void desktop_theme_outline(lv_obj_t *object, lv_color_t color)
{
    if (!DESKTOP_THEME_TECH) {
        return;
    }

    lv_obj_set_style_outline_color(object, color, 0);
    lv_obj_set_style_outline_width(object, 1, 0);
    lv_obj_set_style_outline_pad(object, -1, 0);
}

static inline void desktop_theme_style_keyboard(lv_obj_t *keyboard)
{
    if (!DESKTOP_THEME_TECH) {
        return;
    }

    lv_obj_set_style_bg_color(keyboard, lv_color_hex(MONITOR_PANEL), 0);
    desktop_theme_outline(keyboard, lv_color_hex(MONITOR_BORDER));
    lv_obj_set_style_bg_color(keyboard, lv_color_hex(MONITOR_CONTROL), LV_PART_ITEMS);
    lv_obj_set_style_bg_color(keyboard, lv_color_hex(MONITOR_CONTROL_ACTIVE),
                              LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_text_color(keyboard, lv_color_hex(MONITOR_TEXT), LV_PART_ITEMS);
    lv_obj_set_style_border_color(keyboard, lv_color_hex(MONITOR_BORDER), LV_PART_ITEMS);
    lv_obj_set_style_border_width(keyboard, 1, LV_PART_ITEMS);
}
