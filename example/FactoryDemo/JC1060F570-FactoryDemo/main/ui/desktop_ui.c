#include "desktop_ui.h"
#include "desktop_app.h"
#include "battery_service.h"
#include "settings/battery_display_prefs.h"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "lvgl.h"
#include "sdkconfig.h"
#include "display.h"
#include "desktop_font.h"
#include "desktop_theme.h"
#include "desktop_sleep_view.h"
#include "power_idle.h"
#include "power_sleep.h"
#include "sleep_timeout.h"
#include "assets_storage.h"
#include "desktop_language.h"
#include "video/desktop_boot_video.h"
#include "music_player_service.h"
#include "weather/desktop_weather_bar.h"
#include "desktop_exit_gesture.h"
#include "desktop_wallpaper.h"
#include "wifi_service.h"
#include "time_policy.h"
#include "time_service.h"
#include "weather_service.h"

#define L(key) desktop_language_lookup(key)

#define PAD_W 1024
#define PAD_H 600
#define DESKTOP_MARGIN_X 32
#define DESKTOP_TOP 72
#define DESKTOP_BOTTOM 64
#define DESKTOP_TILE_GAP_X 12
#define DESKTOP_TILE_GAP_Y 12
/** @brief Desktop pages contain five columns and two rows. */
#define DESKTOP_COLUMNS 5
#define DESKTOP_ROWS 2
/** @brief Launch-overlay icon size in pixels. */
#define LAUNCH_ICON_SIZE 96

/** @brief Wi-Fi listener lock timeout and periodic state refresh interval, in milliseconds. */
#define WIFI_INDICATOR_LOCK_TIMEOUT_MS 100
#define WIFI_INDICATOR_REFRESH_PERIOD_MS 60000

/** @brief LVGL lock timeout for scheduling a language rebuild from another task. */
#define LANGUAGE_SWITCH_LOCK_TIMEOUT_MS 1000

/** @brief Poll desktop idle time and update the sleep clock once per second. */
#define IDLE_POLL_PERIOD_MS 1000

/** @brief Shared fullscreen workspace insets in pixels. */
#define FULLSCREEN_INSET_X 40
#define FULLSCREEN_INSET_Y 24

#define C_CANVAS      DESKTOP_THEME_COLOR(0xDCE8F5, MONITOR_SCREEN)
#define C_BLACK       lv_color_black()
#define C_SURFACE     DESKTOP_THEME_COLOR(0xF7FAFD, MONITOR_PANEL)
#define C_CONTROL     DESKTOP_THEME_COLOR(0xE2ECF6, MONITOR_CONTROL)
#define C_INK         DESKTOP_THEME_COLOR(0x122033, MONITOR_TEXT)
#define C_INK_MUTED   DESKTOP_THEME_COLOR(0x53667B, MONITOR_MUTED)
#define C_ACCENT      DESKTOP_THEME_COLOR(0x147EFB, MONITOR_CYAN)
#define C_ACCENT_SOFT DESKTOP_THEME_COLOR(0xD9EAFF, MONITOR_CONTROL_ACTIVE)
#define C_SUCCESS     DESKTOP_THEME_COLOR(0x22A96B, MONITOR_GAUGE_LOW)
#define C_BORDER      DESKTOP_THEME_COLOR(0xD9E0E7, MONITOR_BORDER)
#define C_STATUS      DESKTOP_THEME_COLOR(0x101A2B, MONITOR_PANEL)
#define C_STATUS_TEXT DESKTOP_THEME_COLOR(0xF8FBFF, MONITOR_TEXT)
#define C_STATUS_HIGHLIGHT DESKTOP_THEME_COLOR(0xF8FBFF, MONITOR_CYAN)
#define C_PAGE_INACTIVE DESKTOP_THEME_COLOR(0xE2ECF6, MONITOR_BORDER)

#define C_DESKTOP_LABEL_TEXT lv_color_white()
#define BATTERY_CHARGING_STATE LV_STATE_USER_1

static bool desktop_icons_ready(void)
{
#if CONFIG_FACTORY_DESKTOP_ICONS_EMBEDDED
    return true;
#else
    return assets_storage_icons_ready();
#endif
}

#define DESKTOP_PAGE_COUNT 2U
#if CONFIG_ESP_BOARD_JC8048F550 && CONFIG_FACTORY_DESKTOP_ICONS_EMBEDDED
#define DESKTOP_GRID_COUNT DESKTOP_PAGE_COUNT
#else
#define DESKTOP_GRID_COUNT 1U
#endif
#define DESKTOP_APPS_PER_PAGE (DESKTOP_COLUMNS * DESKTOP_ROWS)

static const desktop_app_t *s_shortcuts[DESKTOP_PAGE_COUNT * DESKTOP_APPS_PER_PAGE];
static size_t s_shortcut_count;

static void collect_shortcuts(void)
{
    s_shortcut_count = 0;
    for (size_t i = 0; i < desktop_registered_app_count; ++i) {
        const desktop_app_t *app = desktop_registered_apps[i];
        if (app->hidden) {
            continue;
        }
        if (s_shortcut_count == sizeof(s_shortcuts) / sizeof(s_shortcuts[0])) {
            ESP_LOGE("desktop_ui", "Desktop shortcut capacity exceeded");
            break;
        }
        size_t index = s_shortcut_count++;
        while (index > 0 && s_shortcuts[index - 1]->order > app->order) {
            s_shortcuts[index] = s_shortcuts[index - 1];
            --index;
        }
        s_shortcuts[index] = app;
    }
}

static const char *app_label(const desktop_app_t *app)
{
    return app->title != NULL ? app->title : L(app->title_key);
}

static const char *app_caption(const desktop_app_t *app)
{
    return app->title != NULL ? app->title : L(app->caption_key);
}

static const char *app_icon_caption(const desktop_app_t *app)
{
    return app->title != NULL ? app->title : L(app->icon_key);
}

static const void *app_icon_source(const desktop_app_t *app)
{
    return DESKTOP_THEME_TECH && app->icon.tech != NULL ? app->icon.tech : app->icon.classic;
}

static lv_obj_t *s_root;
/** @brief Own desktop widgets in a container that can be hidden during boot playback. */
static lv_obj_t *s_desktop;
static bool s_desktop_hidden;
static uint16_t s_screen_width;
static uint16_t s_screen_height;
static lv_obj_t *s_grids[DESKTOP_GRID_COUNT];
static lv_obj_t *s_page_dots[DESKTOP_PAGE_COUNT];
static lv_obj_t *s_clock_label;
static lv_obj_t *s_wifi_icon;
static lv_obj_t *s_bt_icon;
static lv_obj_t *s_charge_icon;
static lv_obj_t *s_battery_percent;
static lv_obj_t *s_battery_bar;
static lv_obj_t *s_power_percent;
static lv_obj_t *s_power_bar;
static lv_obj_t *s_power_charging;
#if CONFIG_BATTERY_MONITOR_ENABLED
static lv_obj_t *s_power_adc_voltage;
static lv_obj_t *s_power_cell_voltage;
#endif
#if CONFIG_ESP_BOARD_JC1060F570C
static lv_obj_t *s_power_estimate_supply;
#endif
/** @brief Cache the Bluetooth icon state; the LVGL clock timer polls for changes. */
static bool s_bt_indicator_shown;
static lv_timer_t *s_wifi_timer;
static bool s_wifi_indicator_registered;

/** @brief Queue desktop labels while boot video is visible and apply them in bounded batches. */
#define DEFERRED_TEXT_MAX 48U
#define DEFERRED_TEXT_LEN 72U
#define DEFERRED_TEXT_PER_TICK 6U
#define DEFERRED_TEXT_TICK_MS 10U
/** @brief Boot-video completion polling interval in milliseconds. */
#define DESKTOP_REVEAL_POLL_MS 20U

typedef struct {
    lv_obj_t *label;
    char text[DEFERRED_TEXT_LEN];
} deferred_text_t;

static deferred_text_t s_deferred[DEFERRED_TEXT_MAX];
static size_t s_deferred_count;
static lv_timer_t *s_deferred_timer;
static bool s_defer_text;

static int64_t s_build_mark;

static void deferred_tiles_drop(void);
#if CONFIG_FACTORY_DESKTOP_ICONS_EMBEDDED
static void deferred_tiles_flush(void);
#endif

static void build_phase(const char *name)
{
    if (!s_defer_text) {
        return;
    }
    const int64_t now = esp_timer_get_time();
    ESP_LOGI("desktop_ui", "build phase %-16s %4d ms", name, (int)((now - s_build_mark) / 1000));
    s_build_mark = now;
}

/**
 * @brief Discard pending text before its labels are destroyed.
 */
static void deferred_text_drop(void)
{
    s_deferred_count = 0U;
    if (s_deferred_timer != NULL) {
        lv_timer_delete(s_deferred_timer);
        s_deferred_timer = NULL;
    }
}

/**
 * @brief Set text immediately or defer it while boot video covers the desktop.
 * @param label Label to update.
 * @param text Text to display.
 */
static void set_label_text(lv_obj_t *label, const char *text)
{
    const char *value = text == NULL ? "" : text;
    const size_t length = strlen(value);
    if (!s_defer_text || length == 0U || length >= DEFERRED_TEXT_LEN ||
        s_deferred_count >= DEFERRED_TEXT_MAX) {
        lv_label_set_text(label, value);
        return;
    }
    deferred_text_t *entry = &s_deferred[s_deferred_count++];
    entry->label = label;
    memcpy(entry->text, value, length + 1U);
    /** Initialize deferred labels with empty text. */
    lv_label_set_text(label, "");
}

static void deferred_text_apply(lv_timer_t *timer)
{
    /** Wait for boot-video coverage to end before applying deferred text. */
    if (desktop_boot_video_is_playing()) {
        return;
    }
    size_t applied = 0U;
    while (s_deferred_count > 0U && applied < DEFERRED_TEXT_PER_TICK) {
        const deferred_text_t entry = s_deferred[0];
        --s_deferred_count;
        memmove(&s_deferred[0], &s_deferred[1], s_deferred_count * sizeof(s_deferred[0]));
        /** Preserve text already supplied by a live status callback. */
        if (lv_label_get_text(entry.label)[0] == '\0') {
            lv_label_set_text(entry.label, entry.text);
            /** Recompute label bounds before repainting newly assigned text. */
            lv_obj_update_layout(entry.label);
            lv_obj_invalidate(entry.label);
        }
        ++applied;
    }
    if (s_deferred_count == 0U) {
        lv_timer_delete(timer);
        s_deferred_timer = NULL;
    }
}

/**
 * @brief Create the desktop container and hide it while boot video covers the display.
 * @return The desktop root container.
 */
static lv_obj_t *desktop_root(void)
{
    if (s_desktop == NULL) {
        /** Use a black screen background during the transition from boot video. */
        lv_obj_t *screen = lv_screen_active();
        lv_obj_set_style_bg_color(screen, lv_color_hex(0x000000), 0);
        lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
        s_desktop = lv_obj_create(lv_screen_active());
        lv_obj_set_pos(s_desktop, 0, 0);
        lv_obj_set_size(s_desktop, s_screen_width, s_screen_height);
        lv_obj_clear_flag(s_desktop, LV_OBJ_FLAG_SCROLLABLE);
        /** Resolve container dimensions before building size-dependent children. */
        lv_obj_mark_layout_as_dirty(s_desktop);
        lv_obj_update_layout(s_desktop);
    }
    return s_desktop;
}

static void refresh_status_bar(void);

/**
 * @brief Reveal SPIFFS tiles near video completion and embedded tiles after video teardown.
 * @param timer LVGL reveal timer.
 */
static void desktop_reveal_cb(lv_timer_t *timer)
{
    if (s_defer_text) {
        return;
    }
#if CONFIG_FACTORY_DESKTOP_ICONS_EMBEDDED
    if (desktop_boot_video_is_playing()) {
        return;
    }
    deferred_tiles_flush();
#endif
    if (desktop_boot_video_covers_desktop()) {
        return;
    }
    lv_timer_delete(timer);
    if (s_desktop == NULL || !s_desktop_hidden) {
        return;
    }
    s_desktop_hidden = false;
    refresh_status_bar();
    lv_obj_remove_flag(s_desktop, LV_OBJ_FLAG_HIDDEN);
    ESP_LOGI("desktop_ui", "desktop shown");
}

/** @brief Written by the Wi-Fi event task and read by the LVGL task. */
static volatile bool s_wifi_indicator_connected;
static volatile bool s_wifi_indicator_pending;
static lv_obj_t *s_modal;
static lv_obj_t *s_modal_panel;
static lv_obj_t *s_modal_title;
static lv_obj_t *s_modal_subtitle;
static lv_obj_t *s_modal_content;
static lv_obj_t *s_full;
static bool s_app_launching;
static lv_obj_t *s_full_header;
static lv_obj_t *s_full_title;
static lv_obj_t *s_full_subtitle;
static lv_obj_t *s_full_body;
static lv_obj_t *s_full_close_button;
static lv_obj_t *s_full_exit_strip;
static desktop_exit_gesture_t s_full_exit_gesture;
static bool s_full_exit_tracking;
static bool s_full_exit_requested;
static lv_obj_t *s_toast;
static lv_timer_t *s_toast_timer;
static lv_timer_t *s_clock_timer;
static lv_timer_t *s_idle_timer;
static bool s_idle_activity_hooked;
static bool s_sleeping;
static power_idle_state_t s_idle_policy;
static power_sleep_state_t s_sleep_power;
static const desktop_app_t *s_active_app;
static desktop_app_host_t s_app_host;
static lv_timer_t *s_app_close_timer;
static lv_obj_t *s_app_close_cover;
static const desktop_app_t *s_open_after_close;
static bool s_rebuild_after_close;
static desktop_language_t s_pending_language;
static bool s_language_switch_pending;
static bool s_font_reload_pending;
static desktop_theme_t s_pending_theme;
static desktop_theme_t s_desktop_theme;
static bool s_theme_switch_pending;
static uint32_t s_theme_switch_started;
/** @brief Keep font-notice state across desktop rebuilds. */
static bool s_font_notice_shown;
/** @brief Font preference to apply after the active app has closed. */
static char s_pending_font[DESKTOP_FONT_NAME_MAX];
static uint8_t s_current_page;
static void populate_desktop_grids(void);
static void close_full_cb(lv_event_t *event);
static void sleep_enter(void);
static void full_exit_strip_cb(lv_event_t *event);
static void settings_language_cb(desktop_language_t language);
static bool request_language_switch(desktop_language_t language);
static void settings_font_cb(const char *file_name);
static bool settings_theme_cb(desktop_theme_t theme);
static void complete_desktop_transition(lv_timer_t *timer);
static void open_full_screen(const desktop_app_t *app);

static void rebind_desktop_fonts(void)
{
    const lv_font_t *font = desktop_font_get_primary();
    if (s_root != NULL && font != NULL) {
        lv_obj_set_style_text_font(s_root, font, 0);
    }
    if (s_clock_label != NULL) {
        lv_obj_set_style_text_font(s_clock_label, desktop_font_get_artist(), 0);
    }
    if (s_grids[0] != NULL) {
        deferred_text_drop();
        deferred_tiles_drop();
        populate_desktop_grids();
    }
}

static void style_plain(lv_obj_t *obj, lv_color_t bg, int radius)
{
    /** Yield the display lock to boot-video rendering during desktop construction. */
    desktop_boot_video_yield();
    lv_obj_remove_style_all(obj);
    lv_obj_set_style_bg_color(obj, bg, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_grad_dir(obj, LV_GRAD_DIR_NONE, 0);
    lv_obj_set_style_radius(obj, radius, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
}

static void style_surface(lv_obj_t *obj, lv_color_t bg, int radius)
{
    style_plain(obj, bg, radius);
    lv_obj_set_style_border_width(obj, 1, 0);
    lv_obj_set_style_border_color(obj, C_BORDER, 0);
    lv_obj_set_style_border_opa(obj, LV_OPA_COVER, 0);
}

static lv_obj_t *make_label(lv_obj_t *parent, const char *text, lv_color_t color, int x, int y)
{
    desktop_boot_video_yield();
    lv_obj_t *label = lv_label_create(parent);
    set_label_text(label, text);
    lv_obj_set_style_text_color(label, color, 0);
    lv_obj_set_pos(label, x, y);
    return label;
}

static lv_obj_t *make_button(lv_obj_t *parent, const char *text, int x, int y, int w, int h,
                             lv_color_t bg, lv_event_cb_t cb, void *user_data)
{
    lv_obj_t *button = lv_button_create(parent);
    style_surface(button, bg, DESKTOP_THEME_VALUE(12, 4));
    lv_obj_set_pos(button, x, y);
    lv_obj_set_size(button, w, h);
    lv_obj_set_style_bg_color(button, C_ACCENT_SOFT, LV_STATE_PRESSED);
    lv_obj_set_style_border_color(button, C_ACCENT, LV_STATE_FOCUSED);
    lv_obj_set_style_border_width(button, 2, LV_STATE_FOCUSED);
    if (cb != NULL) {
        lv_obj_add_event_cb(button, cb, LV_EVENT_CLICKED, user_data);
    }
    lv_obj_t *label = lv_label_create(button);
    set_label_text(label, text);
    lv_obj_set_style_text_color(label, C_INK, 0);
    lv_obj_center(label);
    return button;
}

static lv_obj_t *make_card(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *card = lv_obj_create(parent);
    style_surface(card, C_SURFACE, DESKTOP_THEME_VALUE(16, 4));
    lv_obj_set_pos(card, x, y);
    lv_obj_set_size(card, w, h);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    return card;
}

/**
 * @brief Centre white captions below icons; double-strike only built-in bitmap fonts.
 * @param tile Tile that owns the caption.
 * @param top Caption position below the centred icon.
 * @param text Caption text.
 * @param tile_width Tile width in pixels.
 */
static void make_icon_caption(lv_obj_t *tile, int32_t top, const char *text, int tile_width)
{
    const lv_font_t *font = desktop_font_get_artist();
    lv_obj_t *caption = make_label(tile, text, C_DESKTOP_LABEL_TEXT, 0, 0);
    lv_obj_set_style_text_font(caption, font, 0);
    lv_obj_set_width(caption, tile_width);
    lv_obj_set_style_text_align(caption, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_clear_flag(caption, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(caption, LV_ALIGN_TOP_MID, 0, top);

    if (desktop_font_using_sd_font()) {
        return;
    }

    lv_obj_t *weight = make_label(tile, text, C_DESKTOP_LABEL_TEXT, 0, 0);
    lv_obj_set_style_text_font(weight, font, 0);
    lv_obj_set_width(weight, tile_width);
    lv_obj_set_style_text_align(weight, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_clear_flag(weight, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(weight, LV_ALIGN_TOP_MID, 1, top);
}

static void toast_hide_cb(lv_timer_t *timer)
{
    if (s_toast != NULL) {
        lv_obj_add_flag(s_toast, LV_OBJ_FLAG_HIDDEN);
    }
    lv_timer_pause(timer);
}

static void style_toast(void)
{
    style_plain(s_toast, C_STATUS, DESKTOP_THEME_VALUE(12, 4));
    desktop_theme_outline(s_toast, C_BORDER);
    lv_obj_set_style_text_color(s_toast, C_STATUS_TEXT, 0);
    lv_obj_set_style_pad_hor(s_toast, 16, 0);
    lv_obj_set_style_pad_ver(s_toast, 12, 0);
    lv_obj_align(s_toast, LV_ALIGN_BOTTOM_RIGHT, -20, -20);
}

static void show_toast(const char *message)
{
    lv_label_set_text(s_toast, message);
    lv_obj_remove_flag(s_toast, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_toast);
    if (s_toast_timer == NULL) {
        s_toast_timer = lv_timer_create(toast_hide_cb, 2600, NULL);
    } else {
        lv_timer_set_period(s_toast_timer, 2600);
        lv_timer_reset(s_toast_timer);
        lv_timer_resume(s_toast_timer);
    }
}

static lv_obj_t *set_text_pair(lv_obj_t *parent, int y, const char *label, const char *value)
{
    lv_obj_t *row = make_card(parent, 0, y, 456, 48);
    make_label(row, label, C_INK_MUTED, 14, 15);
    lv_obj_t *value_label = make_label(row, value, DESKTOP_THEME_VALUE(C_INK, C_ACCENT), 220, 15);
    lv_obj_set_width(value_label, 220);
    lv_obj_set_style_text_align(value_label, LV_TEXT_ALIGN_RIGHT, 0);
    return value_label;
}

static void close_modal_cb(lv_event_t *event)
{
    (void)event;
    lv_obj_add_flag(s_modal, LV_OBJ_FLAG_HIDDEN);
}

static void set_exit_strip_covered(bool covered)
{
    if (s_full_exit_strip == NULL) {
        return;
    }
    if (covered) {
        lv_obj_add_flag(s_full_exit_strip, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(s_full_exit_strip, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(s_full_exit_strip);
    }
}

static void full_exit_strip_cb(lv_event_t *event)
{
    if (event == NULL || s_full_exit_strip == NULL) {
        return;
    }

    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) {
        if (lv_indev_active() != NULL) {
            lv_point_t point;
            lv_indev_get_point(lv_indev_active(), &point);
            if (point.x >= 0 && point.y >= 0 && point.x < s_screen_width &&
                point.y < s_screen_height) {
                s_full_exit_tracking = desktop_exit_gesture_begin(
                    &s_full_exit_gesture, (uint16_t)point.x, (uint16_t)point.y);
                s_full_exit_requested = false;
            }
        }
    } else if (code == LV_EVENT_PRESSING && s_full_exit_tracking &&
               !s_full_exit_requested && lv_indev_active() != NULL) {
        lv_point_t point;
        lv_indev_get_point(lv_indev_active(), &point);
        if (point.x >= 0 && point.y >= 0 && point.x < s_screen_width &&
            point.y < s_screen_height &&
            desktop_exit_gesture_update(&s_full_exit_gesture, (uint16_t)point.x,
                                       (uint16_t)point.y) == DESKTOP_EXIT_GESTURE_EXIT) {
            s_full_exit_requested = true;
            close_full_cb(NULL);
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        s_full_exit_tracking = false;
        desktop_exit_gesture_end(&s_full_exit_gesture);
    }

    lv_event_stop_bubbling(event);
}

static bool finish_app_close(void)
{
    if (s_active_app == NULL) {
        return true;
    }
    if (s_active_app->prepare_close != NULL && !s_active_app->prepare_close()) {
        return false;
    }

    if (s_active_app->close != NULL) {
        s_active_app->close();
    }
    if (s_app_close_cover != NULL) {
        lv_obj_delete(s_app_close_cover);
        s_app_close_cover = NULL;
    }
    lv_obj_clean(s_full_body);
    lv_obj_add_flag(s_full, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_full_exit_strip, LV_OBJ_FLAG_HIDDEN);
    s_full_exit_tracking = false;
    s_full_exit_requested = false;
    desktop_exit_gesture_end(&s_full_exit_gesture);
    s_active_app = NULL;
    return true;
}

static bool schedule_desktop_transition(void)
{
    if (s_app_close_timer == NULL) {
        s_app_close_timer = lv_timer_create(complete_desktop_transition, 30, NULL);
    }
    if (s_app_close_timer == NULL) {
        ESP_LOGE("desktop_ui", "Allocation failed for desktop transition");
        return false;
    }
    return true;
}

static void request_app_close(void)
{
    (void)schedule_desktop_transition();
}

static void close_full_cb(lv_event_t *event)
{
    (void)event;
    request_app_close();
}

static void modal_backdrop_cb(lv_event_t *event)
{
    if (lv_event_get_target_obj(event) == s_modal) {
        close_modal_cb(event);
    }
}

static void prepare_modal(const char *title, const char *subtitle)
{
    lv_label_set_text(s_modal_title, title);
    lv_label_set_text(s_modal_subtitle, subtitle);
    lv_obj_clean(s_modal_content);
    lv_obj_remove_flag(s_modal, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_modal);
}

static void power_action_cb(lv_event_t *event)
{
    desktop_text_key_t action_key =
        (desktop_text_key_t)(uintptr_t)lv_event_get_user_data(event);
    /** Use the shared sleep-entry path for explicit power-menu requests. */
    if (action_key == DESKTOP_TEXT_POWER_SLEEP) {
        close_modal_cb(event);
        sleep_enter();
        return;
    }
    const char *action = L(action_key);
    char message[64];
    snprintf(message, sizeof(message), L(DESKTOP_TEXT_ACTION_SENT), action);
    close_modal_cb(event);
    show_toast(message);
}

static lv_obj_t *create_battery_icon(lv_obj_t *parent, lv_obj_t **level_bar, int height)
{
    const int body_width = (26 * height + 7) / 14;
    const int terminal_width = (3 * height + 7) / 14;
    const lv_color_t outline = DESKTOP_THEME_COLOR(0x8394A8, MONITOR_BORDER);
    lv_obj_t *icon = lv_obj_create(parent);
    lv_obj_remove_style_all(icon);
    lv_obj_set_size(icon, body_width + terminal_width, height);
    lv_obj_set_clickable(icon, false);
    lv_obj_set_scrollable(icon, false);

    lv_obj_t *bar = lv_bar_create(icon);
    lv_obj_set_size(bar, body_width, height);
    lv_obj_align(bar, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_set_clickable(bar, false);
    lv_obj_set_scrollable(bar, false);
    lv_bar_set_range(bar, 0, 100);
    lv_obj_set_style_bg_color(bar, DESKTOP_THEME_VALUE(C_CONTROL, C_CANVAS), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(bar, outline, LV_PART_MAIN);
    lv_obj_set_style_border_width(bar, 1, LV_PART_MAIN);
    lv_obj_set_style_pad_all(bar, 2, LV_PART_MAIN);
    lv_obj_set_style_radius(bar, 4, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar, C_SUCCESS, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(bar, 2, LV_PART_INDICATOR);
    lv_obj_t *terminal = lv_obj_create(icon);
    lv_obj_remove_style_all(terminal);
    lv_obj_set_size(terminal, terminal_width, (6 * height + 7) / 14);
    lv_obj_align(terminal, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_set_style_radius(terminal, 1, 0);
    lv_obj_set_style_bg_color(terminal, outline, 0);
    lv_obj_set_style_bg_opa(terminal, LV_OPA_COVER, 0);
    lv_obj_set_clickable(terminal, false);
    lv_obj_set_scrollable(terminal, false);
    *level_bar = bar;
    lv_obj_set_hidden(icon, true);
    return icon;
}

static void update_battery_bar(lv_obj_t *bar, const battery_snapshot_t *state)
{
    lv_obj_set_hidden(lv_obj_get_parent(bar), !state->capacity_valid);
    if (state->capacity_valid) {
        lv_bar_set_value(bar, state->percent, LV_ANIM_OFF);
    }
}

#if CONFIG_BATTERY_MONITOR_ENABLED
static void update_voltage_label(lv_obj_t *label, int mv)
{
    if (mv > 0) {
        lv_label_set_text_fmt(label, "%d mV", mv);
    } else {
        lv_label_set_text(label, "-- mV");
    }
}
#endif

#if CONFIG_ESP_BOARD_JC1060F570C
static void update_estimate_supply(const battery_snapshot_t *state)
{
    desktop_text_key_t source = DESKTOP_TEXT_POWER_UNKNOWN_SUPPLY;
    if (state->supply_mode == BATTERY_SUPPLY_EXTERNAL) {
        source = DESKTOP_TEXT_POWER_EXTERNAL;
    } else if (state->supply_mode == BATTERY_SUPPLY_BATTERY) {
        source = DESKTOP_TEXT_POWER_BATTERY_SUPPLY;
    }
    if (state->estimate_mv > 0) {
        lv_label_set_text_fmt(s_power_estimate_supply, "%d mV / %s", state->estimate_mv, L(source));
    } else {
        lv_label_set_text_fmt(s_power_estimate_supply, "-- mV / %s", L(source));
    }
}
#endif

void desktop_ui_refresh_battery(void)
{
    const battery_snapshot_t state = battery_service_get_snapshot();
    char percent[12] = "--%";
    if (state.capacity_valid) {
        snprintf(percent, sizeof(percent), "%d%%", state.percent);
    }
    if (s_battery_percent != NULL) {
        update_battery_bar(s_battery_bar, &state);
        lv_label_set_text(s_battery_percent, percent);
        lv_obj_set_hidden(s_battery_percent, !battery_display_show_percent());
        const bool show_charge = battery_display_show_icon() && state.charging_known && state.charging;
        lv_obj_set_hidden(s_charge_icon, !show_charge);
        if (DESKTOP_THEME_TECH) {
            lv_obj_set_state(s_battery_bar, BATTERY_CHARGING_STATE, show_charge);
        }
    }
    if (s_power_percent != NULL && !lv_obj_is_hidden(s_modal)) {
        update_battery_bar(s_power_bar, &state);
        lv_label_set_text(s_power_percent, percent);
        desktop_text_key_t status = DESKTOP_TEXT_POWER_DETECTING;
        if (state.charging_known) {
            status = state.charging ? DESKTOP_TEXT_POWER_CHARGING : DESKTOP_TEXT_POWER_NOT_CHARGING;
        }
        lv_label_set_text(s_power_charging, L(status));
#if CONFIG_BATTERY_MONITOR_ENABLED
        update_voltage_label(s_power_adc_voltage, state.adc_pin_mv);
        update_voltage_label(s_power_cell_voltage, state.cell_mv);
#endif
#if CONFIG_ESP_BOARD_JC1060F570C
        update_estimate_supply(&state);
#endif
    }
}

static void open_power(void)
{
    prepare_modal(L(DESKTOP_TEXT_APP_POWER), L(DESKTOP_TEXT_POWER_TITLE));
    s_power_percent = set_text_pair(s_modal_content, 0, L(DESKTOP_TEXT_POWER_BATTERY), "--%");
    lv_obj_null_on_delete(&s_power_percent);
    lv_obj_t *icon = create_battery_icon(lv_obj_get_parent(s_power_percent), &s_power_bar, 14);
    lv_obj_align(icon, LV_ALIGN_RIGHT_MID, -70, 0);
    lv_obj_null_on_delete(&s_power_bar);
    s_power_charging = set_text_pair(s_modal_content, 54, L(DESKTOP_TEXT_POWER_CHARGE_ESTIMATE), "");
    lv_obj_null_on_delete(&s_power_charging);
    set_text_pair(s_modal_content, 108, L(DESKTOP_TEXT_POWER_SAVING), L(DESKTOP_TEXT_POWER_NOT_ENABLED));
#if CONFIG_BATTERY_MONITOR_ENABLED
    s_power_adc_voltage = set_text_pair(s_modal_content, 162, L(DESKTOP_TEXT_POWER_ADC_VOLTAGE), "-- mV");
    lv_obj_null_on_delete(&s_power_adc_voltage);
    s_power_cell_voltage = set_text_pair(s_modal_content, 216, L(DESKTOP_TEXT_POWER_CELL_VOLTAGE), "-- mV");
    lv_obj_null_on_delete(&s_power_cell_voltage);
#endif
#if CONFIG_ESP_BOARD_JC1060F570C
    s_power_estimate_supply = set_text_pair(s_modal_content, 270, L(DESKTOP_TEXT_POWER_ESTIMATE_SUPPLY), "");
    lv_obj_null_on_delete(&s_power_estimate_supply);
    const int button_y = 324;
#elif CONFIG_BATTERY_MONITOR_ENABLED
    const int button_y = 270;
#else
    const int button_y = 174;
#endif
    desktop_ui_refresh_battery();
    make_button(s_modal_content, L(DESKTOP_TEXT_POWER_SLEEP), 0, button_y, 142, 66, C_CONTROL,
                power_action_cb, (void *)(uintptr_t)DESKTOP_TEXT_POWER_SLEEP);
    make_button(s_modal_content, L(DESKTOP_TEXT_POWER_RESTART), 157, button_y, 142, 66, C_CONTROL,
                power_action_cb, (void *)(uintptr_t)DESKTOP_TEXT_POWER_RESTART);
    make_button(s_modal_content, L(DESKTOP_TEXT_POWER_SHUTDOWN), 314, button_y, 142, 66, C_CONTROL,
                power_action_cb, (void *)(uintptr_t)DESKTOP_TEXT_POWER_SHUTDOWN);
}

/**
 * @brief Persist dismissal of the font notice and close the dialog.
 * @param event LVGL button event.
 */
static void font_notice_never_cb(lv_event_t *event)
{
    const esp_err_t result = desktop_font_disable_boot_notice();
    if (result != ESP_OK) {
        ESP_LOGW("desktop_ui", "could not store the font notice choice: %s",
                 esp_err_to_name(result));
    }
    close_modal_cb(event);
}

static void show_font_notice(void)
{
    lv_label_set_text(s_modal_title, L(DESKTOP_TEXT_FONT_NOTICE_TITLE));
    lv_label_set_text(s_modal_subtitle, "");
    lv_obj_clean(s_modal_content);

    lv_obj_t *body = lv_label_create(s_modal_content);
    lv_label_set_text(body, L(DESKTOP_TEXT_FONT_NOTICE_BODY));
    lv_obj_set_style_text_color(body, C_INK, 0);
    lv_obj_set_width(body, LV_PCT(100));
    lv_label_set_long_mode(body, LV_LABEL_LONG_WRAP);

    make_button(s_modal_content, L(DESKTOP_TEXT_FONT_NOTICE_NEVER), 0, 150, 224, 66, C_CONTROL,
                font_notice_never_cb, NULL);
    make_button(s_modal_content, L(DESKTOP_TEXT_FONT_NOTICE_OK), 248, 150, 224, 66, C_ACCENT_SOFT,
                close_modal_cb, NULL);

    lv_obj_remove_flag(s_modal, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_modal);
}

/**
 * @brief Select display-filling geometry for fullscreen applications.
 */
static void fullscreen_apply_body_padding(void)
{
    if (s_full_body == NULL) {
        return;
    }

    /** Apply the shared workspace insets. */
    lv_obj_set_style_pad_top(s_full_body, FULLSCREEN_INSET_Y, 0);
    lv_obj_set_style_pad_bottom(s_full_body, FULLSCREEN_INSET_Y, 0);
    lv_obj_set_style_pad_left(s_full_body, FULLSCREEN_INSET_X, 0);
    lv_obj_set_style_pad_right(s_full_body, FULLSCREEN_INSET_X, 0);
}

static void build_full_screen(const desktop_app_t *app)
{
    s_full_exit_tracking = false;
    s_full_exit_requested = false;
    desktop_exit_gesture_end(&s_full_exit_gesture);
    set_exit_strip_covered(app->use_own_exit_gesture);

    const uint32_t canvas = app->themed_canvas && DESKTOP_THEME_TECH
                            ? app->tech_canvas_hex : app->canvas_hex;
    lv_obj_set_style_bg_color(s_full_body, lv_color_hex(canvas), 0);
    lv_obj_set_style_bg_opa(s_full_body, LV_OPA_COVER, 0);
    if (app->full_bleed) {
        lv_obj_set_style_pad_all(s_full_body, 0, 0);
    } else {
        fullscreen_apply_body_padding();
    }
    lv_label_set_text(s_full_title, app_label(app));
    lv_label_set_text(s_full_subtitle,
                      app->subtitle_key == 0 ? "" : L(app->subtitle_key));
    lv_obj_clean(s_full_body);
    lv_obj_set_layout(s_full_body, LV_LAYOUT_NONE);
    lv_obj_add_flag(s_full_header, LV_OBJ_FLAG_HIDDEN);
    if (app->show_home_button) {
        lv_obj_remove_flag(s_full_close_button, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_full_close_button, LV_OBJ_FLAG_HIDDEN);
    }

    s_app_host = (desktop_app_host_t){
        .body = s_full_body,
        .frame = s_full,
        .title = s_full_title,
        .subtitle = s_full_subtitle,
        .close_button = s_full_close_button,
        .width = s_screen_width,
        .height = s_screen_height,
        .show_toast = show_toast,
        .request_close = request_app_close,
        .set_exit_strip_covered = set_exit_strip_covered,
        .refresh_fonts = rebind_desktop_fonts,
        .change_language = settings_language_cb,
        .change_font = settings_font_cb,
        .change_theme = settings_theme_cb,
    };
    s_active_app = app;
    if (!app->open(&s_app_host)) {
        if (!finish_app_close()) {
            request_app_close();
        }
        return;
    }

    lv_obj_remove_flag(s_full, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_full);
    if (app->use_own_exit_gesture) {
        lv_obj_move_foreground(s_full_body);
    } else if (!lv_obj_has_flag(s_full_exit_strip, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_move_foreground(s_full_exit_strip);
    }
    if (app->show_home_button) {
        lv_obj_move_foreground(s_full_close_button);
    }
}

/**
 * @brief Show launch feedback before initializing an application.
 * @param app Application entry containing its icon and title.
 * @return Launch overlay object.
 */
static lv_obj_t *show_app_launch_screen(const desktop_app_t *app)
{
    /* On the active screen, LVGL's cover check skips the wallpaper and tiles underneath. */
    lv_obj_t *launch = lv_obj_create(s_root);
    style_plain(launch, C_CANVAS, 0);
    lv_obj_set_size(launch, s_screen_width, s_screen_height);
    lv_obj_set_pos(launch, 0, 0);
    lv_obj_set_style_text_font(launch, lv_obj_get_style_text_font(s_root, 0), 0);
    lv_obj_clear_flag(launch, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(launch, LV_OBJ_FLAG_CLICKABLE);

    const void *icon_source = app_icon_source(app);
    if (desktop_icons_ready() && icon_source != NULL) {
        lv_obj_t *icon = lv_image_create(launch);
        lv_image_set_src(icon, icon_source);
        lv_obj_set_size(icon, LAUNCH_ICON_SIZE, LAUNCH_ICON_SIZE);
        lv_image_set_inner_align(icon, LV_IMAGE_ALIGN_CONTAIN);
        lv_obj_align(icon, LV_ALIGN_CENTER, 0, -76);
        lv_obj_clear_flag(icon, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    } else {
        lv_obj_t *badge = lv_obj_create(launch);
        style_plain(badge, lv_color_hex(app->color_hex), DESKTOP_THEME_VALUE(20, 4));
        desktop_theme_outline(badge, C_BORDER);
        lv_obj_set_size(badge, 80, 80);
        lv_obj_align(badge, LV_ALIGN_CENTER, 0, -76);
        lv_obj_clear_flag(badge, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

        char initial[2] = {app->key[0], '\0'};
        if (initial[0] >= 'a' && initial[0] <= 'z') {
            initial[0] -= 'a' - 'A';
        }
        lv_obj_t *symbol = make_label(badge, initial, C_STATUS_TEXT, 0, 0);
        lv_obj_set_style_text_font(symbol, lv_font_get_default(), 0);
        lv_obj_center(symbol);
    }

    lv_obj_t *title = make_label(launch, app_label(app), C_INK, 0, 0);
    lv_obj_set_width(title, s_screen_width - 40);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, -6);
    lv_obj_t *status = make_label(launch, L(DESKTOP_TEXT_APP_LAUNCH_STARTING),
                                  DESKTOP_THEME_VALUE(C_INK, C_ACCENT), 0, 0);
    lv_obj_align(status, LV_ALIGN_CENTER, 0, 34);
    lv_obj_t *hint = make_label(launch, L(DESKTOP_TEXT_APP_LAUNCH_HINT), C_INK_MUTED, 0, 0);
    lv_obj_set_width(hint, s_screen_width - 40);
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(hint, LV_ALIGN_CENTER, 0, 72);

    /** Flush the launch overlay under the LVGL lock before building the application. */
    lv_refr_now(lv_obj_get_display(s_root));
    return launch;
}

static void open_full_screen(const desktop_app_t *app)
{
    if (s_app_launching || app == NULL || s_root == NULL) {
        return;
    }

    s_app_launching = true;
    deferred_text_drop();
    const uint32_t started = lv_tick_get();
    lv_obj_t *launch = show_app_launch_screen(app);
    const uint32_t feedback_ms = lv_tick_elaps(started);
    const uint32_t build_started = lv_tick_get();
    build_full_screen(app);
    const uint32_t build_ms = lv_tick_elaps(build_started);
    lv_obj_delete(launch);
    if (lv_indev_active() != NULL) {
        lv_indev_wait_release(lv_indev_active());
    }
    const uint32_t render_started = lv_tick_get();
    lv_refr_now(lv_obj_get_display(s_root));
    const uint32_t render_ms = lv_tick_elaps(render_started);
    s_app_launching = false;
    const uint32_t total_ms = lv_tick_elaps(started);
    ESP_LOGI("desktop_ui", "app-launch app=%s feedback_ms=%" PRIu32 " total_ms=%" PRIu32
             " build_ms=%" PRIu32 " render_ms=%" PRIu32,
             app->key, feedback_ms, total_ms, build_ms, render_ms);
}

static void reset_ui_object_pointers(void)
{
    s_root = NULL;
    memset(s_grids, 0, sizeof(s_grids));
    for (size_t i = 0; i < sizeof(s_page_dots) / sizeof(s_page_dots[0]); ++i) {
        s_page_dots[i] = NULL;
    }
    s_clock_label = NULL;
    s_wifi_icon = NULL;
    s_bt_icon = NULL;
    s_charge_icon = NULL;
    s_battery_percent = NULL;
    s_battery_bar = NULL;
    s_bt_indicator_shown = false;
    desktop_weather_bar_reset();
    s_modal = NULL;
    s_modal_panel = NULL;
    s_modal_title = NULL;
    s_modal_subtitle = NULL;
    s_modal_content = NULL;
    s_full = NULL;
    s_full_header = NULL;
    s_full_title = NULL;
    s_full_subtitle = NULL;
    s_full_body = NULL;
    s_full_close_button = NULL;
    s_full_exit_strip = NULL;
    s_full_exit_tracking = false;
    s_full_exit_requested = false;
    s_toast = NULL;
}

static void complete_desktop_transition(lv_timer_t *timer)
{
    if (!finish_app_close()) {
        if (s_app_close_cover == NULL) {
            s_app_close_cover = lv_obj_create(s_full);
            lv_obj_remove_style_all(s_app_close_cover);
            lv_obj_set_size(s_app_close_cover, LV_PCT(100), LV_PCT(100));
            lv_obj_set_scrollable(s_app_close_cover, false);
            lv_obj_set_clickable(s_app_close_cover, true);
            lv_obj_set_hidden(s_full_exit_strip, true);
        }
        return;
    }
    lv_timer_delete(timer);
    s_app_close_timer = NULL;
    const bool reload_font = s_font_reload_pending;
    const bool select_language = s_language_switch_pending;
    const bool select_theme = s_theme_switch_pending;
    const bool rebuild = s_rebuild_after_close;
    const desktop_app_t *open = s_open_after_close;
    s_font_reload_pending = false;
    s_language_switch_pending = false;
    s_theme_switch_pending = false;
    s_rebuild_after_close = false;
    s_open_after_close = NULL;

    const desktop_language_t language = s_pending_language;
    const bool language_changed = select_language && desktop_language_select(language);
    if (language_changed) {
        weather_service_set_language(language == DESKTOP_LANGUAGE_CHINESE);
    }
    const bool font_applied = reload_font &&
                              desktop_font_select_sd(s_pending_font) == ESP_OK;
    const esp_err_t theme_result = select_theme ? desktop_theme_select(s_pending_theme) : ESP_OK;
    /* A resumed app covers the desktop. Rebuild its background once it becomes visible. */
    const bool reveal_changed_theme = open == NULL && s_desktop_theme != desktop_theme_get();
    if (language_changed || reload_font || rebuild || reveal_changed_theme) {
        desktop_ui_create();
    }

    if (language_changed) {
        char message[96];
        snprintf(message, sizeof(message), L(DESKTOP_TEXT_SETTINGS_LANGUAGE_SWITCHED),
                 language == DESKTOP_LANGUAGE_CHINESE
                     ? L(DESKTOP_TEXT_SETTINGS_LANGUAGE_CHINESE)
                     : L(DESKTOP_TEXT_SETTINGS_LANGUAGE_ENGLISH));
        show_toast(message);
    } else if (reload_font && font_applied) {
        char message[DESKTOP_FONT_NAME_MAX + 64U];
        const char *font_name = *s_pending_font
                                    ? s_pending_font : L(DESKTOP_TEXT_SETTINGS_FONT_BUILTIN);
        snprintf(message, sizeof(message), L(DESKTOP_TEXT_SETTINGS_FONT_SWITCHED),
                 font_name);
        show_toast(message);
    } else if (reload_font) {
        show_toast(L(DESKTOP_TEXT_SETTINGS_FONT_FAILED));
    }
    if (open != NULL) {
        open_full_screen(open);
    }
    if (select_theme && theme_result == ESP_OK) {
        if (s_active_app != NULL && s_active_app == open) {
            ESP_LOGI("desktop_ui", "theme-switch app=%s total_ms=%" PRIu32,
                     open->key, lv_tick_elaps(s_theme_switch_started));
        }
        style_toast();
        char message[96];
        snprintf(message, sizeof(message), L(DESKTOP_TEXT_SETTINGS_THEME_SWITCHED),
                 L(DESKTOP_THEME_TECH ? DESKTOP_TEXT_SETTINGS_THEME_TECH
                                     : DESKTOP_TEXT_SETTINGS_THEME_DEFAULT));
        show_toast(message);
    } else if (select_theme) {
        ESP_LOGW("desktop_ui", "Unable to save theme: %s", esp_err_to_name(theme_result));
        show_toast(L(DESKTOP_TEXT_SETTINGS_APPLY_FAILED));
    }
}

static bool request_language_switch(desktop_language_t language)
{
    if (s_language_switch_pending ||
        (language == DESKTOP_LANGUAGE_CHINESE && !desktop_language_chinese_available())) {
        return false;
    }
    s_pending_language = language;
    s_language_switch_pending = schedule_desktop_transition();
    return s_language_switch_pending;
}

/**
 * @brief Schedule the desktop rebuild requested by settings.
 * @param language Language requested in settings.
 */
static void settings_language_cb(desktop_language_t language)
{
    (void)request_language_switch(language);
}

/**
 * @brief Acquire the LVGL adapter lock before scheduling a language rebuild from another task.
 * @param language Requested language.
 * @param user_data Callback context (unused).
 * @return true when the switch request is accepted; false if unavailable, pending or the lock cannot be acquired.
 */
static bool request_language_listener(desktop_language_t language, void *user_data)
{
    (void)user_data;
    if (!lvgl_display_lock(LANGUAGE_SWITCH_LOCK_TIMEOUT_MS)) {
        return false;
    }
    const bool accepted = request_language_switch(language);
    lvgl_display_unlock();
    return accepted;
}

static void settings_font_cb(const char *file_name)
{
    if (s_font_reload_pending) {
        return;
    }
    snprintf(s_pending_font, sizeof(s_pending_font), "%s", file_name != NULL ? file_name : "");
    s_font_reload_pending = schedule_desktop_transition();
}

static bool settings_theme_cb(desktop_theme_t theme)
{
    if (theme == desktop_theme_get() || s_app_close_timer != NULL) {
        return false;
    }
    if (!schedule_desktop_transition()) {
        show_toast(L(DESKTOP_TEXT_SETTINGS_APPLY_FAILED));
        return false;
    }
    s_pending_theme = theme;
    s_theme_switch_started = lv_tick_get();
    s_theme_switch_pending = true;
    s_open_after_close = s_active_app;
    return true;
}

static void app_button_cb(lv_event_t *event)
{
    const desktop_app_t *app = lv_event_get_user_data(event);
    if (s_active_app == NULL && s_app_close_timer == NULL) {
        open_full_screen(app);
    } else if (schedule_desktop_transition()) {
        s_open_after_close = app;
    }
}

static void power_button_cb(lv_event_t *event)
{
    (void)event;
    open_power();
}

/** @brief Defer SPIFFS tile decoding by timer; fill embedded tiles after video teardown. */
#define DEFERRED_TILE_MAX 24U
#define DEFERRED_TILE_PER_TICK 1U
#define DEFERRED_TILE_TICK_MS 20U

typedef struct {
    lv_obj_t *tile;
    const desktop_app_t *app;
    const char *caption;
    int32_t tile_width;
    int32_t tile_height;
    int32_t icon_size;
    bool use_image_icons;
} deferred_tile_t;

static deferred_tile_t s_deferred_tiles[DEFERRED_TILE_MAX];
static size_t s_deferred_tile_count;
static lv_timer_t *s_deferred_tile_timer;
static bool s_defer_tiles;

/**
 * @brief Build the icon, launch event and caption for one tile.
 * @param tile Tile object to populate.
 * @param app Application entry.
 * @param caption_text Text displayed under the icon.
 * @param tile_width Width of the tile in pixels.
 * @param tile_height Height of the tile in pixels.
 * @param icon_size Icon size in pixels.
 * @param use_image_icons Whether to use image icons.
 */
static void build_tile_content(lv_obj_t *tile, const desktop_app_t *app,
                               const char *caption_text, int32_t tile_width, int32_t tile_height,
                               int32_t icon_size, bool use_image_icons)
{
    lv_obj_t *icon = NULL;
    int32_t icon_height = icon_size;
    const void *source = app_icon_source(app);
    if (use_image_icons && source != NULL) {
        icon = lv_image_create(tile);
        lv_image_set_src(icon, source);
        icon_height = lv_image_get_src_height(icon);
    } else {
        icon = lv_obj_create(tile);
        style_plain(icon, lv_color_hex(app->color_hex), 20);
        lv_obj_set_size(icon, icon_size, icon_size);
        lv_obj_t *glyph = make_label(icon, app_icon_caption(app), C_STATUS_TEXT, 0, 0);
        lv_obj_center(glyph);
    }
    /** Restrict app launching to the icon bounds. */
    lv_obj_add_flag(icon, LV_OBJ_FLAG_CLICKABLE);
    /** Bubble icon gestures to the desktop page handler. */
    lv_obj_add_flag(icon, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(icon, app_button_cb, LV_EVENT_CLICKED, (void *)app);
    /** Use icon opacity for press feedback. */
    lv_obj_set_style_opa(icon, LV_OPA_70, LV_STATE_PRESSED);
    /** Centre the icon and caption as one group. */
    const int32_t icon_top = tile_height / 2 - icon_height / 2 - 14;
    lv_obj_align(icon, LV_ALIGN_TOP_MID, 0, icon_top);
    make_icon_caption(tile, icon_top + icon_height + 8, caption_text, tile_width);
}

static void deferred_tiles_drop(void)
{
    s_deferred_tile_count = 0U;
    if (s_deferred_tile_timer != NULL) {
        lv_timer_delete(s_deferred_tile_timer);
        s_deferred_tile_timer = NULL;
    }
}

static void deferred_tiles_apply(lv_timer_t *timer)
{
    if (desktop_boot_video_is_playing() || s_active_app != NULL) {
        return;
    }
    size_t applied = 0U;
    while (s_deferred_tile_count > 0U && applied < DEFERRED_TILE_PER_TICK) {
        const deferred_tile_t entry = s_deferred_tiles[0];
        --s_deferred_tile_count;
        memmove(&s_deferred_tiles[0], &s_deferred_tiles[1],
                s_deferred_tile_count * sizeof(s_deferred_tiles[0]));
        build_tile_content(entry.tile, entry.app, entry.caption, entry.tile_width,
                           entry.tile_height, entry.icon_size, entry.use_image_icons);
        ++applied;
    }
    if (s_deferred_tile_count == 0U) {
        lv_timer_delete(timer);
        s_deferred_tile_timer = NULL;
    }
}

#if CONFIG_FACTORY_DESKTOP_ICONS_EMBEDDED
static void deferred_tiles_flush(void)
{
    if (s_deferred_tile_count == 0U) {
        return;
    }
    /** Finish pending tile content before revealing the desktop. */
    while (s_deferred_tile_count > 0U) {
        const deferred_tile_t entry = s_deferred_tiles[0];
        --s_deferred_tile_count;
        memmove(&s_deferred_tiles[0], &s_deferred_tiles[1],
                s_deferred_tile_count * sizeof(s_deferred_tiles[0]));
        build_tile_content(entry.tile, entry.app, entry.caption, entry.tile_width,
                           entry.tile_height, entry.icon_size, entry.use_image_icons);
    }
    if (s_deferred_tile_timer != NULL) {
        lv_timer_delete(s_deferred_tile_timer);
        s_deferred_tile_timer = NULL;
    }
}
#endif

static void populate_grid(lv_obj_t *grid, uint8_t page)
{
    const bool use_image_icons = desktop_icons_ready();
    const int grid_width = s_screen_width > (2U * DESKTOP_MARGIN_X)
                               ? s_screen_width - 2U * DESKTOP_MARGIN_X
                               : 1;
    const int grid_height = s_screen_height > (DESKTOP_TOP + DESKTOP_BOTTOM)
                                ? s_screen_height - DESKTOP_TOP - DESKTOP_BOTTOM
                                : 1;
    const int tile_width = (grid_width - (DESKTOP_COLUMNS - 1) * DESKTOP_TILE_GAP_X) / DESKTOP_COLUMNS;
    const int tile_height = (grid_height - (DESKTOP_ROWS - 1) * DESKTOP_TILE_GAP_Y) / DESKTOP_ROWS;
    const int icon_size = tile_width > 16 && tile_height > 56
                              ? (tile_width - 16 < 82 ? tile_width - 16 : 82)
                              : 1;

    lv_obj_clean(grid);
    const size_t start = page * DESKTOP_APPS_PER_PAGE;
    for (size_t i = 0; i < DESKTOP_APPS_PER_PAGE && start + i < s_shortcut_count; ++i) {
        const desktop_app_t *app = s_shortcuts[start + i];
        const int row = i / DESKTOP_COLUMNS;
        const int col = i % DESKTOP_COLUMNS;
        lv_obj_t *tile = lv_button_create(grid);
        style_plain(tile, C_CANVAS, 18);
        /** Keep tiles transparent over the wallpaper. */
        lv_obj_set_style_bg_opa(tile, LV_OPA_TRANSP, 0);
        lv_obj_add_flag(tile, LV_OBJ_FLAG_GESTURE_BUBBLE);
        /** Keep tile backgrounds outside the launch hit area. */
        lv_obj_clear_flag(tile, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_pos(tile, col * (tile_width + DESKTOP_TILE_GAP_X),
                       row * (tile_height + DESKTOP_TILE_GAP_Y));
        lv_obj_set_size(tile, tile_width, tile_height);
        const char *caption = app_caption(app);
        if (s_defer_tiles && s_deferred_tile_count < DEFERRED_TILE_MAX) {
            deferred_tile_t *entry = &s_deferred_tiles[s_deferred_tile_count++];
            entry->tile = tile;
            entry->app = app;
            entry->caption = caption;
            entry->tile_width = tile_width;
            entry->tile_height = tile_height;
            entry->icon_size = icon_size;
            entry->use_image_icons = use_image_icons;
        } else {
            build_tile_content(tile, app, caption, tile_width, tile_height, icon_size, use_image_icons);
            /** Yield the display lock between tile builds during boot playback. */
            desktop_boot_video_yield();
        }
    }
}

static void populate_desktop_grids(void)
{
    for (size_t i = 0; i < DESKTOP_GRID_COUNT; ++i) {
        populate_grid(s_grids[i], DESKTOP_GRID_COUNT == 1 ? s_current_page : i);
    }
}

static void update_page_dots(uint8_t page)
{
    for (size_t i = 0; i < sizeof(s_page_dots) / sizeof(s_page_dots[0]); i++) {
        lv_obj_set_style_bg_color(s_page_dots[i], i == page ? C_ACCENT : C_PAGE_INACTIVE, 0);
        lv_obj_set_width(s_page_dots[i], i == page ? 28 : 12);
    }
}

static void select_desktop_page(uint8_t page)
{
    if (page == s_current_page) {
        return;
    }
#if DESKTOP_GRID_COUNT > 1
    lv_obj_set_hidden(s_grids[s_current_page], true);
    lv_obj_set_hidden(s_grids[page], false);
#else
    deferred_text_drop();
    deferred_tiles_drop();
    populate_grid(s_grids[0], page);
#endif
    s_current_page = page;
    update_page_dots(page);
    char message[48];
    snprintf(message, sizeof(message), L(DESKTOP_TEXT_PAGE_SHOWN), page + 1);
    show_toast(message);
}

static void gesture_cb(lv_event_t *event)
{
    ESP_LOGD("desktop_ui", "gesture on %p (desktop root %p)",
             (void *)lv_event_get_current_target(event), (void *)s_root);
    if (!lv_obj_has_flag(s_modal, LV_OBJ_FLAG_HIDDEN) || !lv_obj_has_flag(s_full, LV_OBJ_FLAG_HIDDEN)) {
        return;
    }

    lv_indev_t *indev = lv_indev_active();
    lv_dir_t direction = lv_indev_get_gesture_dir(indev);
    uint8_t page = s_current_page;
    if (direction == LV_DIR_LEFT && page + 1U < DESKTOP_PAGE_COUNT) {
        page++;
    } else if (direction == LV_DIR_RIGHT && page > 0) {
        page--;
    } else {
        return;
    }

    /* A swipe can start on a launch icon that survives the page switch. */
    lv_indev_wait_release(indev);
    select_desktop_page(page);
}

static void page_cb(lv_event_t *event)
{
    uint8_t page = (uint8_t)(uintptr_t)lv_event_get_user_data(event);
    select_desktop_page(page);
}

static void create_modal(void)
{
    s_modal = lv_obj_create(s_root);
    style_plain(s_modal, DESKTOP_THEME_VALUE(C_STATUS, C_CANVAS), 0);
    lv_obj_set_style_bg_opa(s_modal, DESKTOP_THEME_VALUE(LV_OPA_50, LV_OPA_70), 0);
    lv_obj_set_size(s_modal, s_screen_width, s_screen_height);
    lv_obj_set_pos(s_modal, 0, 0);
    lv_obj_add_event_cb(s_modal, modal_backdrop_cb, LV_EVENT_CLICKED, NULL);

    s_modal_panel = make_card(s_modal, 0, 0, 520, 480);
    lv_obj_center(s_modal_panel);
    lv_obj_add_flag(s_modal_panel, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_t *section = make_label(s_modal_panel, "Desktop",
                                   DESKTOP_THEME_VALUE(C_INK_MUTED, C_ACCENT), 24, 23);
    lv_obj_set_style_text_font(section, &lv_font_montserrat_14, 0);
    s_modal_title = make_label(s_modal_panel, L(DESKTOP_TEXT_APP_STATUS), C_INK, 96, 19);
    s_modal_subtitle = make_label(s_modal_panel, L(DESKTOP_TEXT_STATUS_SUBTITLE), C_INK_MUTED, 96, 43);
    make_button(s_modal_panel, L(DESKTOP_TEXT_CLOSE), 458, 16, 42, 42, C_CONTROL, close_modal_cb, NULL);
    s_modal_content = lv_obj_create(s_modal_panel);
    style_plain(s_modal_content, C_SURFACE, 0);
    lv_obj_set_pos(s_modal_content, 24, 82);
    lv_obj_set_size(s_modal_content, 472, 396);
    lv_obj_clear_flag(s_modal_content, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_modal, LV_OBJ_FLAG_HIDDEN);
}

static void create_full_screen(void)
{
    s_full = lv_obj_create(s_root);
    style_plain(s_full, C_BLACK, 0);
    lv_obj_set_pos(s_full, 0, 0);
    lv_obj_set_size(s_full, s_screen_width, s_screen_height);
    /** Reset fullscreen scroll offsets before reopening an app. */
    lv_obj_clear_flag(s_full, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_scroll_to(s_full, 0, 0, LV_ANIM_OFF);
    lv_obj_set_style_transform_pivot_x(s_full, 0, 0);
    lv_obj_set_style_transform_pivot_y(s_full, 0, 0);
    s_full_header = lv_obj_create(s_full);
    lv_obj_t *header = s_full_header;
    style_plain(header, C_BLACK, 0);
    lv_obj_set_pos(header, 0, 0);
    lv_obj_set_size(header, s_screen_width, 1);
    lv_obj_add_flag(header, LV_OBJ_FLAG_HIDDEN);
    s_full_title = make_label(header, L(DESKTOP_TEXT_APPLICATIONS), C_STATUS_TEXT, 40, 14);
    s_full_subtitle = make_label(header, L(DESKTOP_TEXT_DESKTOP_APPLICATIONS), C_STATUS_TEXT, 40, 38);
    s_full_body = lv_obj_create(s_full);

    style_plain(s_full_body, C_CANVAS, 0);
    lv_obj_set_pos(s_full_body, 0, 0);
    lv_obj_set_size(s_full_body, s_screen_width, s_screen_height);
    fullscreen_apply_body_padding();
    lv_obj_clear_flag(s_full_body, LV_OBJ_FLAG_SCROLLABLE);
    s_full_close_button = make_button(s_full, L(DESKTOP_TEXT_BACK_HOME), 828, 12, 156, 44,
                                       C_SURFACE, close_full_cb, NULL);
    lv_obj_align(s_full_close_button, LV_ALIGN_TOP_RIGHT, -40, 12);
    /** Provide a transparent bottom-edge swipe zone for leaving fullscreen apps. */
    s_full_exit_strip = lv_obj_create(s_root);
    style_plain(s_full_exit_strip, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(s_full_exit_strip, LV_OPA_TRANSP, 0);
    const int32_t exit_strip_height = 10;
    lv_obj_set_size(s_full_exit_strip, s_screen_width, exit_strip_height);
    lv_obj_align(s_full_exit_strip, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_clear_flag(s_full_exit_strip, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_full_exit_strip, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(s_full_exit_strip, full_exit_strip_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_full_exit_strip, full_exit_strip_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_full_exit_strip, full_exit_strip_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_full_exit_strip, full_exit_strip_cb, LV_EVENT_PRESS_LOST, NULL);
    desktop_exit_gesture_init(&s_full_exit_gesture, s_screen_width, s_screen_height);
    lv_obj_add_flag(s_full, LV_OBJ_FLAG_HIDDEN);
}

static bool desktop_calendar(time_policy_calendar_t *calendar)
{
    time_service_snapshot_t snapshot;
    const time_t now = time(NULL);
    if (calendar == NULL || time_service_get_snapshot(&snapshot) != ESP_OK ||
        snapshot.sync_state != TIME_SYNC_SYNCHRONIZED ||
        !time_policy_is_sane_system_epoch(snapshot.synchronized_epoch) ||
        !time_policy_is_sane_system_epoch((int64_t)now) ||
        !time_policy_is_valid_offset(snapshot.timezone_offset_minutes)) {
        return false;
    }
    return time_policy_epoch_to_calendar((int64_t)now +
                                             (int64_t)snapshot.timezone_offset_minutes * 60,
                                         calendar);
}

/**
 * @brief Check whether the desktop can enter automatic sleep.
 * @return true when the desktop is visible and no launch or modal is active.
 */
static bool desktop_is_foreground(void)
{
    return !s_app_launching && s_full != NULL && s_modal != NULL &&
           lv_obj_has_flag(s_full, LV_OBJ_FLAG_HIDDEN) &&
           lv_obj_has_flag(s_modal, LV_OBJ_FLAG_HIDDEN);
}

static int64_t idle_now_ms(void)
{
    /** Use monotonic time for inactivity tracking. */
    return esp_timer_get_time() / 1000;
}

/**
 * @brief Use the system clock for the sleep display.
 * @param context Callback context (unused).
 * @param [out] hour Receives the local hour.
 * @param [out] minute Receives the local minute.
 * @param [out] second Receives the local second.
 * @return true when local time is available and outputs are valid.
 */
static bool sleep_time_source(void *context, uint8_t *hour, uint8_t *minute, uint8_t *second)
{
    time_policy_calendar_t calendar;
    (void)context;
    if (hour == NULL || minute == NULL || second == NULL || !desktop_calendar(&calendar)) {
        return false;
    }
    *hour = (uint8_t)calendar.hour;
    *minute = (uint8_t)calendar.minute;
    *second = (uint8_t)calendar.second;
    return true;
}

static void sleep_exit(void)
{
    if (!s_sleeping) {
        return;
    }
    /** Restore clock frequency and brightness before revealing the desktop. */
    power_sleep_exit(&s_sleep_power);
    battery_service_set_sleeping(false);
    if (s_clock_timer != NULL) {
        lv_timer_resume(s_clock_timer);
    }
    desktop_sleep_view_destroy();
    s_sleeping = false;
    power_idle_mark_awake(&s_idle_policy, idle_now_ms());
    ESP_LOGI("desktop_ui", "sleep-wake");
}

static void sleep_enter(void)
{
    if (s_sleeping || s_root == NULL || !s_idle_activity_hooked) {
        return;
    }
    /** Place the sleep screen on the system layer above app overlays. */
    desktop_sleep_view_build(lv_display_get_layer_sys(lv_obj_get_display(s_root)),
                           s_screen_width, s_screen_height, sleep_time_source, NULL);
    if (!desktop_sleep_view_is_built()) {
        ESP_LOGW("desktop_ui", "sleep screen unavailable; staying awake");
        return;
    }
    if (s_clock_timer != NULL) {
        /** Suspend status-bar refresh while the sleep screen covers it. */
        lv_timer_pause(s_clock_timer);
    }

    battery_service_set_sleeping(true);
    power_sleep_enter(&s_sleep_power);
    s_sleeping = true;
    power_idle_mark_sleeping(&s_idle_policy);
    ESP_LOGI("desktop_ui", "sleep-enter timeout=%" PRIu32 "s backlight=%s",
             power_idle_get_timeout_seconds(&s_idle_policy),
             s_sleep_power.saved_backlight_valid ? "dimmed" : "unchanged");
}

static void idle_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    const int64_t now_ms = idle_now_ms();
    /** Read the current sleep timeout from settings. */
    power_idle_set_timeout(&s_idle_policy, sleep_timeout_get());

    if (s_sleeping) {
        desktop_sleep_view_refresh();
        return;
    }
    if (!desktop_is_foreground()) {
        /** Restart the idle countdown while an application or modal is open. */
        power_idle_note_activity(&s_idle_policy, now_ms);
        return;
    }
    if (power_idle_should_sleep(&s_idle_policy, now_ms)) {
        sleep_enter();
    }
}

/**
 * @brief Handle wake input on the LVGL adapter task with its lock held.
 * @param event LVGL input event.
 */
static void touch_activity_cb(lv_event_t *event)
{
    (void)event;
    if (s_sleeping) {
        sleep_exit();
        return;
    }
    power_idle_note_activity(&s_idle_policy, idle_now_ms());
}

static void idle_activity_hook_install(void)
{
    if (s_idle_activity_hooked) {
        return;
    }
    lv_indev_t *touch = display_get_touch_indev();
    if (touch == NULL) {
        /** Require a touch wake callback before enabling sleep. */
        ESP_LOGW("desktop_ui", "touch device unavailable; idle sleep stays disabled");
        return;
    }
    lv_indev_add_event_cb(touch, touch_activity_cb, LV_EVENT_PRESSED, NULL);
    /** Treat a held touch as continued activity. */
    lv_indev_add_event_cb(touch, touch_activity_cb, LV_EVENT_PRESSING, NULL);
    power_idle_init(&s_idle_policy, sleep_timeout_get(), idle_now_ms());
    s_idle_activity_hooked = true;
    ESP_LOGI("desktop_ui", "idle sleep armed: timeout=%" PRIu32 "s", sleep_timeout_get());
}

/**
 * @brief Refresh the Wi-Fi icon under the LVGL adapter lock when the desktop exists.
 */
static void wifi_indicator_apply(void)
{
    s_wifi_indicator_pending = false;
    if (s_wifi_icon == NULL) {
        return;
    }
    if (s_wifi_indicator_connected) {
        lv_obj_clear_flag(s_wifi_icon, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_wifi_icon, LV_OBJ_FLAG_HIDDEN);
    }
}

/**
 * @brief Poll Wi-Fi state from the LVGL timer task.
 */
static void wifi_indicator_refresh(void)
{
    s_wifi_indicator_connected = wifi_service_get_state() == WIFI_SERVICE_STATE_CONNECTED;
    wifi_indicator_apply();
}

/**
 * @brief Poll the Bluetooth peer on the LVGL task and repaint only changed state.
 */
static void bt_indicator_refresh(void)
{
    if (s_bt_icon == NULL) {
        return;
    }
    const bool connected = music_player_service_bt_connected();
    if (connected == s_bt_indicator_shown) {
        return;
    }
    s_bt_indicator_shown = connected;
    ESP_LOGI("desktop_ui", "bluetooth link %s", connected ? "up" : "down");
    if (connected) {
        lv_obj_remove_flag(s_bt_icon, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_bt_icon, LV_OBJ_FLAG_HIDDEN);
    }
}

/**
 * @brief Acquire the LVGL lock for event-task updates; defer to the timer if it is busy.
 * @param connected Current Wi-Fi link state.
 * @param user_data Listener context (unused).
 */
static void wifi_link_listener(bool connected, void *user_data)
{
    (void)user_data;
    s_wifi_indicator_connected = connected;
    if (s_wifi_icon == NULL) {
        s_wifi_indicator_pending = true;
        return;
    }
    if (!lvgl_display_lock(WIFI_INDICATOR_LOCK_TIMEOUT_MS)) {
        s_wifi_indicator_pending = true;
        return;
    }
    wifi_indicator_apply();
    lvgl_display_unlock();
}

static void wifi_indicator_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    wifi_indicator_refresh();
}

void desktop_ui_register_wifi_indicator(void)
{
    if (s_wifi_indicator_registered) {
        return;
    }
    if (wifi_service_register_link_listener(wifi_link_listener, NULL) != ESP_OK) {
        ESP_LOGW("desktop_ui", "Wi-Fi status indicator listener unavailable");
        return;
    }
    s_wifi_indicator_registered = true;
    /** Seed cached Wi-Fi state from the service before the next periodic refresh. */
    s_wifi_indicator_connected = wifi_service_get_state() == WIFI_SERVICE_STATE_CONNECTED;
    s_wifi_indicator_pending = true;
}

void desktop_ui_register_weather_widget(void)
{
    /** Attach the weather listener once after service initialization. */
    desktop_weather_bar_register();
}

static void clock_cb(lv_timer_t *timer)
{
    (void)timer;
    char time_text[16];
    time_policy_calendar_t calendar;

    if (!desktop_calendar(&calendar)) {
        snprintf(time_text, sizeof(time_text), "--:--");
    } else {
        snprintf(time_text, sizeof(time_text), "%02u:%02u", calendar.hour, calendar.minute);
    }
    lv_label_set_text(s_clock_label, time_text);

    if (s_wifi_indicator_pending) {
        wifi_indicator_apply();
    }

    desktop_weather_bar_tick();
    desktop_ui_refresh_battery();

    bt_indicator_refresh();
}

static void refresh_status_bar(void)
{
    wifi_indicator_refresh();
    clock_cb(NULL);
}

static lv_obj_t *make_status_label(lv_obj_t *parent, const char *text)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text_static(label, text);
    lv_obj_set_style_text_color(label, C_STATUS_TEXT, 0);
    return label;
}

void desktop_ui_create(void)
{
    if (s_active_app != NULL) {
        s_rebuild_after_close = schedule_desktop_transition();
        return;
    }
    collect_shortcuts();
    uint8_t page = s_current_page < DESKTOP_PAGE_COUNT ? s_current_page : 0;
    /** Register the catalog listener for language-triggered desktop rebuilds. */
    desktop_language_register_listener(request_language_listener, NULL);
    /** Leave sleep before rebuilding desktop objects. */
    sleep_exit();
    if (display_get_size(&s_screen_width, &s_screen_height) != ESP_OK) {
        ESP_LOGE("desktop_ui", "Unable to obtain LCD size from esp_board_manager");
        return;
    }
    const lv_font_t *font = desktop_font_get_primary();
    if (font == NULL) {
        font = lv_font_get_default();
    }

    /** Reset deferred queues and enable text deferral during boot playback. */
    deferred_text_drop();
    deferred_tiles_drop();
    s_defer_text = desktop_boot_video_is_playing();
    const desktop_theme_t theme = desktop_theme_get();
    s_defer_tiles = s_defer_text || (s_root != NULL && s_desktop_theme != theme);
    if (s_defer_tiles) {
        s_deferred_tile_timer = lv_timer_create(deferred_tiles_apply, DEFERRED_TILE_TICK_MS, NULL);
        s_defer_tiles = s_deferred_tile_timer != NULL;
        if (s_defer_tiles) {
            lv_timer_pause(s_deferred_tile_timer);
        }
    }
    s_desktop_theme = theme;
    s_build_mark = esp_timer_get_time();

    build_phase("start");

    if (s_clock_timer != NULL) {
        lv_timer_delete(s_clock_timer);
        s_clock_timer = NULL;
    }
    if (s_wifi_timer != NULL) {
        lv_timer_delete(s_wifi_timer);
        s_wifi_timer = NULL;
    }
    if (s_toast_timer != NULL) {
        lv_timer_delete(s_toast_timer);
        s_toast_timer = NULL;
    }

    lv_obj_t *root = desktop_root();
    if (desktop_boot_video_is_playing() && !s_desktop_hidden) {
        s_desktop_hidden = true;
        lv_obj_add_flag(root, LV_OBJ_FLAG_HIDDEN);
        lv_timer_create(desktop_reveal_cb, DESKTOP_REVEAL_POLL_MS, NULL);
    }
    (void)music_player_service_exit();
    /** Forget the wallpaper pointer before its desktop tree is destroyed. */
    desktop_wallpaper_detach();
    lv_obj_clean(root);
    reset_ui_object_pointers();
    s_root = root;
    s_current_page = page;
    style_plain(s_root, C_CANVAS, 0);
    lv_obj_set_size(s_root, s_screen_width, s_screen_height);
    lv_obj_set_style_text_font(s_root, font, 0);
    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_SCROLLABLE);
    build_phase("cleanup");

    if (!desktop_wallpaper_attach(s_root)) {
        ESP_LOGW("desktop_ui", "wallpaper layer unavailable; using plain desktop colour");
    }
    build_phase("wallpaper");

    lv_obj_t *system_bar = lv_obj_create(s_root);
    style_plain(system_bar, C_STATUS, 0);
    lv_obj_set_style_border_width(system_bar, 1, 0);
    lv_obj_set_style_border_side(system_bar, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(system_bar, C_BORDER, 0);
    lv_obj_set_style_border_opa(system_bar, DESKTOP_THEME_VALUE(LV_OPA_TRANSP, LV_OPA_COVER), 0);
    lv_obj_set_size(system_bar, s_screen_width, 54);
    /** Create the centred clock and right-aligned connection indicators. */
    s_clock_label = make_status_label(system_bar, "");
    lv_obj_set_style_text_color(s_clock_label, C_STATUS_HIGHLIGHT, 0);
    lv_obj_set_style_text_font(s_clock_label, desktop_font_get_artist(), 0);
    lv_obj_align(s_clock_label, LV_ALIGN_CENTER, 0, 0);
    lv_obj_t *indicators = lv_obj_create(system_bar);
    style_plain(indicators, C_STATUS, 0);
    lv_obj_set_size(indicators, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(indicators, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(indicators, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(indicators, 8, 0);
    lv_obj_align(indicators, LV_ALIGN_RIGHT_MID, -22, 0);
    lv_obj_set_scrollable(indicators, false);
    lv_obj_set_clickable(indicators, false);
#if CONFIG_BATTERY_MONITOR_ENABLED
    lv_obj_t *battery_icon = create_battery_icon(indicators, &s_battery_bar, 20);
    s_charge_icon = make_status_label(battery_icon, LV_SYMBOL_CHARGE);
    lv_obj_set_style_text_font(s_charge_icon, &lv_font_montserrat_14, 0);
    lv_obj_set_style_bg_opa(s_charge_icon, LV_OPA_TRANSP, LV_PART_MAIN);
    if (DESKTOP_THEME_TECH) {
        lv_obj_set_style_text_color(s_charge_icon, lv_color_hex(MONITOR_AMBER), 0);
        /* Keep the amber glyph legible over a filled battery. */
        lv_obj_set_style_bg_color(s_battery_bar, lv_color_hex(0x105638),
                                  LV_PART_INDICATOR | BATTERY_CHARGING_STATE);
    }
    lv_obj_align_to(s_charge_icon, s_battery_bar, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_clickable(s_charge_icon, false);
    lv_obj_set_clickable(battery_icon, true);
    lv_obj_set_ext_click_area(battery_icon, 10);
    lv_obj_add_event_cb(battery_icon, power_button_cb, LV_EVENT_CLICKED, NULL);
    s_battery_percent = make_status_label(indicators, "");
    lv_obj_set_clickable(s_battery_percent, true);
    lv_obj_add_event_cb(s_battery_percent, power_button_cb, LV_EVENT_CLICKED, NULL);
#endif
    s_bt_icon = make_status_label(indicators, LV_SYMBOL_BLUETOOTH);
    lv_obj_set_style_text_color(s_bt_icon, C_STATUS_HIGHLIGHT, 0);
    lv_obj_set_style_text_font(s_bt_icon, &lv_font_montserrat_24, 0);
    lv_obj_set_hidden(s_bt_icon, true);
    s_wifi_icon = make_status_label(indicators, LV_SYMBOL_WIFI);
    lv_obj_set_style_text_color(s_wifi_icon, C_STATUS_HIGHLIGHT, 0);
    lv_obj_set_style_text_font(s_wifi_icon, &lv_font_montserrat_24, 0);
    /** Reserve the left status-bar area for weather fields. */
    desktop_weather_bar_build(system_bar);
    refresh_status_bar();
    build_phase("system_bar");

    for (size_t i = 0; i < DESKTOP_GRID_COUNT; ++i) {
        lv_obj_t *grid = lv_obj_create(s_root);
        style_plain(grid, C_CANVAS, 0);
        /** Place wallpaper beneath the transparent desktop grid. */
        lv_obj_set_style_bg_opa(grid, LV_OPA_TRANSP, 0);
        /** Bubble grid and tile gestures to the desktop handler. */
        lv_obj_add_flag(grid, LV_OBJ_FLAG_GESTURE_BUBBLE);
        /** Leave non-icon areas unclickable while the screen receives swipe input. */
        lv_obj_clear_flag(grid, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_pos(grid, DESKTOP_MARGIN_X, DESKTOP_TOP);
        lv_obj_set_size(grid,
                        s_screen_width > (2U * DESKTOP_MARGIN_X)
                            ? s_screen_width - 2U * DESKTOP_MARGIN_X
                            : 1,
                        s_screen_height > (DESKTOP_TOP + DESKTOP_BOTTOM)
                            ? s_screen_height - DESKTOP_TOP - DESKTOP_BOTTOM
                            : 1);
        lv_obj_clear_flag(grid, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_hidden(grid, DESKTOP_GRID_COUNT > 1 && i != page);
        s_grids[i] = grid;
    }

    for (size_t i = 0; i < DESKTOP_PAGE_COUNT; i++) {
        s_page_dots[i] = lv_button_create(s_root);
        style_plain(s_page_dots[i], C_PAGE_INACTIVE, DESKTOP_THEME_VALUE(8, 2));
        lv_obj_set_style_outline_color(s_page_dots[i], C_CANVAS, 0);
        lv_obj_set_style_outline_width(s_page_dots[i], DESKTOP_THEME_VALUE(0, 2), 0);
        lv_obj_set_pos(s_page_dots[i],
                       s_screen_width / 2 - 24 + (int)i * 48,
                       s_screen_height > 34 ? s_screen_height - 34 : 0);
        lv_obj_set_size(s_page_dots[i], 12, 12);
        lv_obj_set_ext_click_area(s_page_dots[i], 16);
        lv_obj_add_event_cb(s_page_dots[i], page_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
    }
    build_phase("grid");

    create_modal();
    create_full_screen();
    lv_obj_remove_event_cb(s_root, gesture_cb);
    lv_obj_add_event_cb(s_root, gesture_cb, LV_EVENT_GESTURE, NULL);
    /** Handle page swipes that reach the screen directly. */
    lv_obj_remove_event_cb(lv_screen_active(), gesture_cb);
    lv_obj_add_event_cb(lv_screen_active(), gesture_cb, LV_EVENT_GESTURE, NULL);
    build_phase("shell");

    s_toast = lv_label_create(s_root);
    style_toast();
    lv_label_set_text(s_toast, "");
    lv_obj_add_flag(s_toast, LV_OBJ_FLAG_HIDDEN);

    populate_desktop_grids();
    update_page_dots(page);
    build_phase("tiles");
    s_clock_timer = lv_timer_create(clock_cb, 1000, NULL);
    s_wifi_timer = lv_timer_create(wifi_indicator_timer_cb, WIFI_INDICATOR_REFRESH_PERIOD_MS, NULL);

    /** Create the persistent desktop idle timer once. */
    idle_activity_hook_install();
    if (s_idle_timer == NULL) {
        s_idle_timer = lv_timer_create(idle_timer_cb, IDLE_POLL_PERIOD_MS, NULL);
    }

    /** Release retired fonts after all widgets have been rebound. */
    desktop_font_release_retired();
    if (!s_font_notice_shown && desktop_font_boot_notice_wanted()) {
        s_font_notice_shown = true;
        show_font_notice();
    }
    build_phase("end");

    /** Schedule deferred labels in bounded batches after desktop construction. */
    if (s_deferred_count > 0U && s_deferred_timer == NULL) {
        s_deferred_timer = lv_timer_create(deferred_text_apply, DEFERRED_TEXT_TICK_MS, NULL);
    }
    if (s_deferred_tile_timer != NULL) {
        lv_timer_resume(s_deferred_tile_timer);
    }
    /** Apply text immediately for objects created after this desktop build. */
    s_defer_text = false;
    s_defer_tiles = false;
}
