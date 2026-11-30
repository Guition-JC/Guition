#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "desktop_language.h"
#include "desktop_theme.h"
#include "lvgl.h"
#include "sdkconfig.h"

typedef struct {
    lv_obj_t *body;
    lv_obj_t *frame;
    lv_obj_t *title;
    lv_obj_t *subtitle;
    lv_obj_t *close_button;
    uint16_t width;
    uint16_t height;
    void (*show_toast)(const char *message);
    void (*request_close)(void);
    void (*set_exit_strip_covered)(bool covered);
    void (*refresh_fonts)(void);
    void (*change_language)(desktop_language_t language);
    void (*change_font)(const char *file_name);
    bool (*change_theme)(desktop_theme_t theme);
} desktop_app_host_t;

typedef struct {
    const void *classic;
    const void *tech;
} desktop_app_icon_t;

/** The host remains valid until close returns. Application callbacks run on the LVGL task. */
typedef struct {
    const char *key;
    const char *title;
    desktop_text_key_t title_key;
    desktop_text_key_t caption_key;
    desktop_text_key_t icon_key;
    desktop_text_key_t subtitle_key;
    desktop_app_icon_t icon;
    uint32_t color_hex;
    uint32_t canvas_hex;
    uint32_t tech_canvas_hex;
    uint8_t order;
    bool themed_canvas;
    bool hidden;
    bool full_bleed;
    bool use_own_exit_gesture;
    bool show_home_button;
    bool (*open)(const desktop_app_host_t *host);
    /** Start or poll teardown. Return false while background work remains. */
    bool (*prepare_close)(void);
    /** Commit teardown before the host removes the app's LVGL tree. */
    void (*close)(void);
} desktop_app_t;

#define DESKTOP_APP_REGISTER(name) const desktop_app_t desktop_app_##name
#define DESKTOP_APP_THEMED_CANVAS(classic_hex, tech_hex) \
    .canvas_hex = (classic_hex), .tech_canvas_hex = (tech_hex), .themed_canvas = true

#if CONFIG_FACTORY_DESKTOP_ICONS_EMBEDDED
#define DESKTOP_APP_ICON_DECLARE(name) LV_IMAGE_DECLARE(name); LV_IMAGE_DECLARE(tech_##name)
#define DESKTOP_APP_ICON(name) { .classic = &name, .tech = &tech_##name }
#else
#define DESKTOP_APP_ICON_DECLARE(name)
#define DESKTOP_APP_ICON(name) \
    { .classic = "A:/assets/icon/" #name ".png", .tech = "A:/assets/ticon/" #name ".png" }
#endif

extern const desktop_app_t *const desktop_registered_apps[];
extern const size_t desktop_registered_app_count;
