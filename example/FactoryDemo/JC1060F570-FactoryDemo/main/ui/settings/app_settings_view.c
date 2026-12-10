/**
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include "app_settings_view.h"

#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "battery_display_prefs.h"
#include "battery_service.h"
#include "desktop_ui.h"
#include "desktop_theme.h"
#include "display.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_netif_ip_addr.h"
#include "ethernet_service.h"
#include "music_player_service.h"
#include "desktop_font.h"
#include "desktop_fullscreen_layout.h"
#include "power_idle.h"
#include "media_catalog_loader.h"
#include "standby_prefs.h"
#include "sleep_timeout.h"
#include "video_player_service.h"
#include "spectrum_prefs_store.h"
#include "time_service.h"
#include "wifi_service.h"
#include "weather_service.h"
#include "include/lvgl/widgets/lv_qrcode.h"

#define L(key) desktop_language_lookup(key)

#define C_CANVAS      DESKTOP_THEME_COLOR(0xDCE8F5, MONITOR_SCREEN)
#define C_SURFACE     DESKTOP_THEME_COLOR(0xF7FAFD, MONITOR_PANEL)
#define C_MUTED       DESKTOP_THEME_COLOR(0xE2ECF6, MONITOR_CONTROL)
#define C_INK         DESKTOP_THEME_COLOR(0x122033, MONITOR_TEXT)
#define C_INK_MUTED   DESKTOP_THEME_COLOR(0x53667B, MONITOR_MUTED)
#define C_ACCENT      DESKTOP_THEME_COLOR(0x147EFB, MONITOR_CYAN)
#define C_ACCENT_SOFT DESKTOP_THEME_COLOR(0xD9EAFF, MONITOR_CONTROL_ACTIVE)
#define C_DIVIDER     DESKTOP_THEME_COLOR(0xD9E0E7, MONITOR_BORDER)

#define SETTINGS_HEADER_HEIGHT 52
#define SETTINGS_BACK_BUTTON_WIDTH 172
#define SETTINGS_CATEGORY_HEIGHT 80
#define SETTINGS_PAGE_MAX_WIDTH 640
#define SETTINGS_SECTION_TITLE_HEIGHT 28
#define SETTINGS_ROW_GAP 10
#define SETTINGS_ROW_HEIGHT 104

#define SETTINGS_ROW_HEIGHT_INLINE 56

#define SETTINGS_ROW_HEIGHT_COMPACT 76

#define SETTINGS_ROW_HEIGHT_LANGUAGE_NOTICE 152
#define SETTINGS_ROW_PAD 16

#define SETTINGS_WEATHER_FIELD_COUNT 8
#define SETTINGS_WEATHER_FIELD_COLUMNS 4
#define SETTINGS_WEATHER_FIELD_WIDTH_PERCENT 24
#define SETTINGS_WEATHER_FIELD_HEIGHT 42
#define SETTINGS_WEATHER_FIELD_GAP 6
#define SETTINGS_WEATHER_ROWS \
    ((SETTINGS_WEATHER_FIELD_COUNT + SETTINGS_WEATHER_FIELD_COLUMNS - 1) / \
     SETTINGS_WEATHER_FIELD_COLUMNS)
#define SETTINGS_ROW_HEIGHT_WEATHER                                     \
    (SETTINGS_ROW_PAD * 2 + 24 +                                        \
     SETTINGS_WEATHER_ROWS * SETTINGS_WEATHER_FIELD_HEIGHT +            \
     (SETTINGS_WEATHER_ROWS - 1) * SETTINGS_WEATHER_FIELD_GAP)
#define SETTINGS_WEATHER_URL_MAX 64

#define SETTINGS_WEATHER_CARD_WIDTH 440
#define SETTINGS_WEATHER_CARD_HEIGHT 360
#define SETTINGS_WEATHER_QR_SIZE 200
#define SETTINGS_SLIDER_HEIGHT 8
#define SETTINGS_KNOB_SIZE 20
#define SETTINGS_SLIDER_CLICK_PAD 16
#define SETTINGS_SWITCH_WIDTH 56
#define SETTINGS_SWITCH_HEIGHT 32
#define SETTINGS_BUTTON_HEIGHT 44
#define SETTINGS_BUTTON_PERCENT 47
#define SETTINGS_SLEEP_OPTION_GAP 4
#define SETTINGS_CARD_RADIUS DESKTOP_THEME_VALUE(14, 4)
#define SETTINGS_BATTERY_CARD_WIDTH 480
#define SETTINGS_BATTERY_CARD_HEIGHT 246
#define SETTINGS_BATTERY_KEYBOARD_HEIGHT 148

#define SETTINGS_FONT_OPTION_GAP 6
#define SETTINGS_FONT_CARD_WIDTH_PERCENT 62
#define SETTINGS_FONT_CARD_HEIGHT_PERCENT 82

#define SETTINGS_VOLUME_MIN 0
#define SETTINGS_VOLUME_MAX 100

/** @brief Idle timeout options in seconds; zero disables automatic sleep. */
static const uint32_t s_sleep_seconds[] = {
    (uint32_t)POWER_IDLE_TIMEOUT_OFF,
    (uint32_t)POWER_IDLE_TIMEOUT_30S,
    (uint32_t)POWER_IDLE_TIMEOUT_1MIN,
    (uint32_t)POWER_IDLE_TIMEOUT_2MIN,
    (uint32_t)POWER_IDLE_TIMEOUT_5MIN,
};
static const desktop_text_key_t s_sleep_label_keys[] = {
    DESKTOP_TEXT_SETTINGS_SLEEP_OFF,
    DESKTOP_TEXT_SETTINGS_SLEEP_30S,
    DESKTOP_TEXT_SETTINGS_SLEEP_1MIN,
    DESKTOP_TEXT_SETTINGS_SLEEP_2MIN,
    DESKTOP_TEXT_SETTINGS_SLEEP_5MIN,
};
#define SETTINGS_SLEEP_OPTION_COUNT (sizeof(s_sleep_seconds) / sizeof(s_sleep_seconds[0]))
_Static_assert(sizeof(s_sleep_label_keys) / sizeof(s_sleep_label_keys[0]) ==
                   SETTINGS_SLEEP_OPTION_COUNT,
               "sleep timeout labels and seconds must describe the same steps");

static app_settings_view_toast_cb_t s_toast_cb;
static app_settings_view_language_cb_t s_language_cb;
static app_settings_view_font_cb_t s_font_cb;
static app_settings_view_theme_cb_t s_theme_cb;
static bool s_theme_resume_pending;
static lv_obj_t *s_backlight_slider;
static lv_obj_t *s_backlight_value;
static lv_obj_t *s_volume_slider;
static lv_obj_t *s_volume_value;
static lv_obj_t *s_mute_switch;
static lv_obj_t *s_bt_switch;
static lv_obj_t *s_sleep_options;
static lv_obj_t *s_standby_options;
static lv_obj_t *s_standby_interval_options;
static lv_obj_t *s_standby_overlay;
static lv_obj_t *s_standby_list;
static lv_obj_t *s_standby_confirm;
static lv_obj_t *s_settings_parent;
static lv_obj_t *s_header;
static lv_obj_t *s_page_title;
static lv_obj_t *s_content;
static lv_obj_t *s_category_menu;
static lv_obj_t *s_page_column;
static lv_obj_t *s_back_button;
static standby_mode_t s_standby_pending_mode;
static bool s_standby_photo_selected[STANDBY_MAX_PHOTOS];
static size_t s_standby_video_selected;
EXT_RAM_BSS_ATTR static standby_prefs_t s_standby_draft;
EXT_RAM_BSS_ATTR static photo_catalog_t s_standby_photo_catalog;
EXT_RAM_BSS_ATTR static video_player_catalog_entry_t s_standby_videos[VIDEO_PLAYER_MAX_ENTRIES];
static size_t s_standby_video_count;
static lv_timer_t *s_standby_header_timer;
static size_t s_standby_checked;
static size_t s_standby_displayable;
static lv_obj_t *s_time_source_options;
static lv_obj_t *s_font_overlay;
static lv_obj_t *s_font_list;
static lv_obj_t *s_weather_fields;
static lv_obj_t *s_weather_overlay;
static lv_obj_t *s_weather_qr;
static lv_obj_t *s_weather_url;
#if CONFIG_BATTERY_MONITOR_ENABLED
static struct {
    lv_obj_t *overlay;
    lv_obj_t *card;
    lv_obj_t *minimum;
    lv_obj_t *maximum;
    lv_obj_t *voltage;
    lv_obj_t *status;
    lv_obj_t *keyboard;
} s_battery_calibration;
#endif

/** @brief Font names remain valid for indexed option callbacks. */
static char s_font_names[DESKTOP_FONT_SD_LIST_MAX][DESKTOP_FONT_NAME_MAX];
static size_t s_font_name_count;

static void settings_toast(const char *message)
{
    if (s_toast_cb != NULL) {
        s_toast_cb(message);
    }
}

static void settings_percent_label_set(lv_obj_t *label, int32_t value)
{
    if (label == NULL) {
        return;
    }
    char text[8];
    snprintf(text, sizeof(text), "%d%%", (int)value);
    lv_label_set_text(label, text);
}

typedef struct {
    lv_style_t card;
    lv_style_t button;
    lv_style_t selected;
    lv_style_t pressed;
    bool initialized;
} settings_styles_t;

static settings_styles_t s_themes[2];
static settings_styles_t *s_styles;

static void settings_init_styles(void)
{
    s_styles = &s_themes[DESKTOP_THEME_TECH ? 1 : 0];
    if (s_styles->initialized) return;
    lv_style_init(&s_styles->card);
    lv_style_set_bg_color(&s_styles->card, C_SURFACE);
    lv_style_set_bg_opa(&s_styles->card, LV_OPA_COVER);
    lv_style_set_radius(&s_styles->card, SETTINGS_CARD_RADIUS);
    if (DESKTOP_THEME_TECH) {
        lv_style_set_outline_color(&s_styles->card, C_DIVIDER);
        lv_style_set_outline_width(&s_styles->card, 1);
        lv_style_set_outline_pad(&s_styles->card, -1);
    }
    lv_style_init(&s_styles->button);
    lv_style_set_bg_color(&s_styles->button, C_MUTED);
    lv_style_set_bg_opa(&s_styles->button, LV_OPA_COVER);
    lv_style_set_border_width(&s_styles->button, 1);
    lv_style_set_border_color(&s_styles->button, C_DIVIDER);
    lv_style_set_radius(&s_styles->button, DESKTOP_THEME_VALUE(12, SETTINGS_CARD_RADIUS));
    lv_style_init(&s_styles->selected);
    lv_style_set_bg_color(&s_styles->selected, C_ACCENT_SOFT);
    lv_style_set_border_width(&s_styles->selected, 2);
    lv_style_set_border_color(&s_styles->selected, C_ACCENT);
    lv_style_init(&s_styles->pressed);
    lv_style_set_bg_color(&s_styles->pressed, C_ACCENT_SOFT);
    s_styles->initialized = true;
}

static void settings_style_card(lv_obj_t *card)
{
    lv_obj_add_style(card, &s_styles->card, 0);
}

static lv_obj_t *settings_overlay_create(lv_obj_t *parent, lv_opa_t opacity)
{
    const int32_t left = lv_obj_get_style_pad_left(parent, LV_PART_MAIN);
    const int32_t top = lv_obj_get_style_pad_top(parent, LV_PART_MAIN);
    lv_obj_t *overlay = lv_obj_create(parent);
    lv_obj_remove_style_all(overlay);
    lv_obj_set_style_bg_color(overlay, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(overlay, opacity, 0);
    lv_obj_set_size(overlay, lv_obj_get_width(parent), lv_obj_get_height(parent));
    lv_obj_set_pos(overlay, -left, -top);
    lv_obj_set_hidden(overlay, true);
    lv_obj_set_ignore_layout(overlay, true);
    lv_obj_set_scrollable(overlay, false);
    return overlay;
}

static lv_obj_t *settings_row(lv_obj_t *parent, const char *title)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    settings_style_card(row);
    lv_obj_set_style_pad_all(row, SETTINGS_ROW_PAD, 0);
    lv_obj_set_width(row, LV_PCT(100));
    lv_obj_set_height(row, SETTINGS_ROW_HEIGHT);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title_label = lv_label_create(row);
    lv_label_set_text(title_label, title);
    lv_obj_set_style_text_color(title_label, C_INK, 0);
    lv_obj_align(title_label, LV_ALIGN_TOP_LEFT, 0, 0);
    return row;
}

static lv_obj_t *settings_row_value(lv_obj_t *row)
{
    lv_obj_t *label = lv_label_create(row);
    lv_label_set_text(label, "");
    lv_obj_set_style_text_color(label, C_INK_MUTED, 0);
    lv_obj_align(label, LV_ALIGN_TOP_RIGHT, 0, 0);
    return label;
}

static lv_obj_t *settings_row_slider(lv_obj_t *row, int32_t minimum, int32_t maximum,
                                     int32_t value)
{
    lv_obj_t *slider = lv_slider_create(row);
    lv_obj_set_width(slider, LV_PCT(100));
    lv_obj_set_height(slider, SETTINGS_SLIDER_HEIGHT);
    lv_obj_align(slider, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_slider_set_range(slider, minimum, maximum);
    lv_slider_set_value(slider, value, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(slider, C_MUTED, LV_PART_MAIN);
    lv_obj_set_style_bg_color(slider, C_ACCENT, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(slider, C_ACCENT, LV_PART_KNOB);
    lv_obj_set_style_radius(slider, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_width(slider, SETTINGS_KNOB_SIZE, LV_PART_KNOB);
    lv_obj_set_style_height(slider, SETTINGS_KNOB_SIZE, LV_PART_KNOB);

    lv_obj_set_ext_click_area(slider, SETTINGS_SLIDER_CLICK_PAD);
    return slider;
}

static lv_obj_t *settings_row_switch(lv_obj_t *row, bool checked)
{
    lv_obj_t *sw = lv_switch_create(row);
    lv_obj_set_size(sw, SETTINGS_SWITCH_WIDTH, SETTINGS_SWITCH_HEIGHT);
    lv_obj_align(sw, LV_ALIGN_RIGHT_MID, 0, 8);
    if (DESKTOP_THEME_TECH) {
        lv_obj_set_style_bg_color(sw, C_MUTED, LV_PART_MAIN);
        lv_obj_set_style_bg_color(sw, C_INK, LV_PART_KNOB);
        lv_obj_set_style_bg_color(sw, C_CANVAS, LV_PART_KNOB | LV_STATE_CHECKED);
    }
    lv_obj_set_style_bg_color(sw, C_ACCENT, LV_PART_INDICATOR | LV_STATE_CHECKED);
    if (checked) {
        lv_obj_add_state(sw, LV_STATE_CHECKED);
    }
    return sw;
}

static lv_obj_t *settings_button(lv_obj_t *parent, const char *text, bool selected)
{
    lv_obj_t *button = lv_button_create(parent);
    lv_obj_remove_style_all(button);
    lv_obj_add_style(button, &s_styles->button, 0);
    if (selected) lv_obj_add_style(button, &s_styles->selected, 0);
    lv_obj_add_style(button, &s_styles->pressed, LV_STATE_PRESSED);
    lv_obj_t *label = lv_label_create(button);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, C_INK, 0);
    lv_obj_center(label);
    return button;
}

static void settings_switch_set(lv_obj_t *sw, bool checked)
{
    if (sw == NULL) {
        return;
    }

    if (checked) {
        lv_obj_add_state(sw, LV_STATE_CHECKED);
    } else {
        lv_obj_remove_state(sw, LV_STATE_CHECKED);
    }
}

/**
 * @brief Read back the applied audio level and mute state.
 */
static void settings_volume_controls_refresh(void)
{
    uint8_t level = 0U;
    bool muted = false;
    if (music_player_service_get_volume(&level, &muted) != ESP_OK) {
        return;
    }
    if (s_volume_slider != NULL) {
        lv_slider_set_value(s_volume_slider, (int32_t)level, LV_ANIM_OFF);
    }
    settings_percent_label_set(s_volume_value, (int32_t)level);
    settings_switch_set(s_mute_switch, muted);
}

/**
 * @brief Apply brightness during dragging and persist it on release.
 * @param event LVGL event that triggered the callback.
 */
static void backlight_slider_cb(lv_event_t *event)
{
    lv_obj_t *slider = lv_event_get_target_obj(event);
    if (slider == NULL) {
        return;
    }

    if (lv_event_get_code(event) == LV_EVENT_RELEASED) {
        (void)display_backlight_persist();
        return;
    }

    const int32_t percent = lv_slider_get_value(slider);
    if (display_backlight_set((uint8_t)percent) != ESP_OK) {
        settings_toast(L(DESKTOP_TEXT_SETTINGS_APPLY_FAILED));
        const uint8_t applied = display_backlight_get();
        if (applied > 0U) {
            lv_slider_set_value(slider, (int32_t)applied, LV_ANIM_OFF);
        }
    }
    settings_percent_label_set(s_backlight_value, lv_slider_get_value(slider));
}

/**
 * @brief Adjust volume, clear mute and persist the final state on release.
 * @param event LVGL event that triggered the callback.
 */
static void volume_slider_cb(lv_event_t *event)
{
    lv_obj_t *slider = lv_event_get_target_obj(event);
    if (slider == NULL) {
        return;
    }

    if (lv_event_get_code(event) == LV_EVENT_RELEASED) {
        (void)music_player_service_save_volume();
        return;
    }

    const int32_t level = lv_slider_get_value(slider);
    if (music_player_service_set_volume((uint8_t)level) != ESP_OK) {
        settings_volume_controls_refresh();
        settings_toast(L(DESKTOP_TEXT_SETTINGS_APPLY_FAILED));
        return;
    }
    settings_percent_label_set(s_volume_value, level);

    if (s_mute_switch != NULL && lv_obj_has_state(s_mute_switch, LV_STATE_CHECKED) &&
        music_player_service_set_mute(false) == ESP_OK) {
        settings_switch_set(s_mute_switch, false);
    }
}

static void mute_switch_cb(lv_event_t *event)
{
    lv_obj_t *sw = lv_event_get_target_obj(event);
    if (sw == NULL) {
        return;
    }
    const bool muted = lv_obj_has_state(sw, LV_STATE_CHECKED);
    if (music_player_service_set_mute(muted) != ESP_OK) {
        bool applied_muted = false;
        uint8_t level = 0U;
        if (music_player_service_get_volume(&level, &applied_muted) == ESP_OK) {
            settings_switch_set(sw, applied_muted);
        }
        settings_toast(L(DESKTOP_TEXT_SETTINGS_APPLY_FAILED));
        return;
    }
    (void)music_player_service_save_volume();
}

/**
 * @brief Switch the Classic Bluetooth controller; audio profiles belong to the music app.
 * @param event LVGL event that triggered the callback.
 */
static void bt_power_switch_cb(lv_event_t *event)
{
    lv_obj_t *sw = lv_event_get_target_obj(event);
    if (sw == NULL) {
        return;
    }
    const bool requested = lv_obj_has_state(sw, LV_STATE_CHECKED);
    const esp_err_t result = music_player_service_set_bt_power(requested);
    if (result != ESP_OK) {
        if (music_player_service_get_bt_power()) {
            lv_obj_add_state(sw, LV_STATE_CHECKED);
        } else {
            lv_obj_remove_state(sw, LV_STATE_CHECKED);
        }
        settings_toast(L(DESKTOP_TEXT_SETTINGS_BLUETOOTH_UNAVAILABLE));
        return;
    }
    settings_toast(requested ? L(DESKTOP_TEXT_SETTINGS_BLUETOOTH_ON)
                             : L(DESKTOP_TEXT_SETTINGS_BLUETOOTH_OFF));
}

static void language_button_cb(lv_event_t *event)
{
    const desktop_language_t language =
        (desktop_language_t)(uintptr_t)lv_event_get_user_data(event);
    if (s_language_cb != NULL) {
        s_language_cb(language);
    }
}

static lv_obj_t *settings_choice_row(lv_obj_t *parent, const char *const *map, lv_event_cb_t clicked)
{
    lv_obj_t *choices = lv_buttonmatrix_create(parent);
    lv_obj_remove_style_all(choices);
    lv_obj_set_size(choices, LV_PCT(100), SETTINGS_BUTTON_HEIGHT);
    lv_obj_align(choices, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_pad_column(choices, SETTINGS_SLEEP_OPTION_GAP, 0);
    lv_obj_add_style(choices, &s_styles->button, LV_PART_ITEMS);
    lv_obj_add_style(choices, &s_styles->selected, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_add_style(choices, &s_styles->pressed, LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_text_color(choices, C_INK, LV_PART_ITEMS);
    lv_buttonmatrix_set_map(choices, map);
    lv_buttonmatrix_set_button_ctrl_all(choices, LV_BUTTONMATRIX_CTRL_CLICK_TRIG |
                                                 LV_BUTTONMATRIX_CTRL_NO_REPEAT);
    lv_obj_add_event_cb(choices, clicked, LV_EVENT_CLICKED, NULL);
    return choices;
}

static void settings_check_choice(lv_obj_t *choices, size_t index, bool checked)
{
    if (checked) lv_buttonmatrix_set_button_ctrl(choices, index, LV_BUTTONMATRIX_CTRL_CHECKED);
    else lv_buttonmatrix_clear_button_ctrl(choices, index, LV_BUTTONMATRIX_CTRL_CHECKED);
}

static void settings_sleep_options_refresh(void);

static void settings_sleep_option_cb(lv_event_t *event)
{
    const size_t index = lv_buttonmatrix_get_selected_button(lv_event_get_target_obj(event));
    if (index >= SETTINGS_SLEEP_OPTION_COUNT) {
        return;
    }
    const esp_err_t stored = sleep_timeout_set(s_sleep_seconds[index]);

    settings_sleep_options_refresh();
    if (stored != ESP_OK) {
        settings_toast(L(DESKTOP_TEXT_SETTINGS_APPLY_FAILED));
        return;
    }
    char message[64];
    snprintf(message, sizeof(message), L(DESKTOP_TEXT_SETTINGS_SLEEP_SET),
             L(s_sleep_label_keys[index]));
    settings_toast(message);
}

static void settings_sleep_options_refresh(void)
{
    if (s_sleep_options == NULL) return;
    const uint32_t current = sleep_timeout_get();
    for (size_t i = 0; i < SETTINGS_SLEEP_OPTION_COUNT; ++i) {
        settings_check_choice(s_sleep_options, i, s_sleep_seconds[i] == current);
    }
}

static void build_sleep_row(lv_obj_t *parent)
{
    static const char *labels[SETTINGS_SLEEP_OPTION_COUNT + 1];
    for (size_t i = 0; i < SETTINGS_SLEEP_OPTION_COUNT; ++i) labels[i] = L(s_sleep_label_keys[i]);
    labels[SETTINGS_SLEEP_OPTION_COUNT] = "";
    lv_obj_t *row = settings_row(parent, L(DESKTOP_TEXT_SETTINGS_SLEEP));
    s_sleep_options = settings_choice_row(row, labels, settings_sleep_option_cb);
    settings_sleep_options_refresh();
}

static const desktop_text_key_t s_standby_mode_labels[] = {
    [STANDBY_CLOCK] = DESKTOP_TEXT_SETTINGS_STANDBY_CLOCK,
    [STANDBY_PHOTOS] = DESKTOP_TEXT_SETTINGS_STANDBY_PHOTOS,
    [STANDBY_VIDEO] = DESKTOP_TEXT_SETTINGS_STANDBY_VIDEO,
    [STANDBY_PCMONITOR] = DESKTOP_TEXT_SETTINGS_STANDBY_PCMONITOR,
};
static const uint16_t s_standby_intervals[] = {3U, 5U, 10U, 30U};
static void settings_standby_mode_cb(lv_event_t *event);
static void settings_standby_interval_cb(lv_event_t *event);

static void settings_standby_options_refresh(void)
{
    if (s_standby_options == NULL) return;
    const standby_mode_t mode = standby_prefs_get()->mode;
    for (size_t i = 0; i < sizeof(s_standby_mode_labels) / sizeof(s_standby_mode_labels[0]); ++i) {
        settings_check_choice(s_standby_options, i, mode == (standby_mode_t)i);
    }
}

static void settings_standby_interval_refresh(void)
{
    if (s_standby_interval_options == NULL) return;
    const uint16_t seconds = standby_prefs_get()->photo_interval_seconds;
    for (size_t i = 0; i < sizeof(s_standby_intervals) / sizeof(s_standby_intervals[0]); ++i) {
        settings_check_choice(s_standby_interval_options, i, seconds == s_standby_intervals[i]);
    }
}

static void settings_standby_catalog_ready(const media_catalog_result_t *result);

static void settings_standby_close(void)
{
    media_catalog_cancel(settings_standby_catalog_ready);
    if (s_standby_header_timer != NULL) {
        lv_timer_delete(s_standby_header_timer);
        s_standby_header_timer = NULL;
    }
    if (s_standby_overlay != NULL) lv_obj_delete(s_standby_overlay);
    s_standby_overlay = NULL;
    s_standby_list = NULL;
    s_standby_confirm = NULL;
}

static void settings_standby_cancel_cb(lv_event_t *event)
{
    (void)event;
    settings_standby_close();
}

static size_t settings_standby_selection_count(void)
{
    if (s_standby_pending_mode == STANDBY_VIDEO)
        return s_standby_video_selected < s_standby_video_count ? 1U : 0U;
    size_t count = 0U;
    for (size_t i = 0U; i < s_standby_photo_catalog.count; ++i)
        if (s_standby_photo_selected[i]) ++count;
    return count;
}

static void settings_standby_item_refresh(size_t index)
{
    lv_obj_t *button = lv_obj_get_child(s_standby_list, (int32_t)index);
    if (button == NULL) return;
    const bool selected = s_standby_pending_mode == STANDBY_VIDEO
        ? s_standby_video_selected == index : s_standby_photo_selected[index];
    const char *name = s_standby_pending_mode == STANDBY_VIDEO
        ? s_standby_videos[index].name : s_standby_photo_catalog.entries[index].name;
    const bool from_sd = s_standby_pending_mode == STANDBY_VIDEO
        ? strncmp(s_standby_videos[index].path, "/sdcard/", 8U) == 0
        : s_standby_photo_catalog.entries[index].source == PHOTO_SOURCE_SD;
    char label[150];
    snprintf(label, sizeof(label), "%s  %s: %s", selected ? "[x]" : "[ ]",
             from_sd ? L(DESKTOP_TEXT_ALBUM_SOURCE_SD) : L(DESKTOP_TEXT_ALBUM_SOURCE_BUILTIN), name);
    lv_label_set_text(lv_obj_get_child(button, 0), label);
    lv_obj_set_style_bg_color(button, selected ? C_ACCENT_SOFT : C_MUTED, 0);
    lv_obj_set_style_border_width(button, selected ? 2 : 1, 0);
    lv_obj_set_style_border_color(button, selected ? C_ACCENT : C_DIVIDER, 0);
}

static void settings_standby_item_cb(lv_event_t *event)
{
    const size_t index = (size_t)(uintptr_t)lv_event_get_user_data(event);
    if (s_standby_pending_mode == STANDBY_VIDEO) {
        if (index >= s_standby_video_count) return;
        const size_t previous = s_standby_video_selected;
        s_standby_video_selected = index;
        if (previous < s_standby_video_count) settings_standby_item_refresh(previous);
    } else {
        if (index >= s_standby_photo_catalog.count) return;
        s_standby_photo_selected[index] = !s_standby_photo_selected[index];
    }
    settings_standby_item_refresh(index);
    if (settings_standby_selection_count() > 0U)
        lv_obj_remove_state(s_standby_confirm, LV_STATE_DISABLED);
    else
        lv_obj_add_state(s_standby_confirm, LV_STATE_DISABLED);
}

static void settings_standby_list_build(void)
{
    lv_obj_clean(s_standby_list);
    const size_t count = s_standby_pending_mode == STANDBY_VIDEO
        ? s_standby_video_count : s_standby_photo_catalog.count;
    if (count == 0U) {
        lv_obj_t *notice = lv_label_create(s_standby_list);
        lv_label_set_text(notice, L(s_standby_pending_mode == STANDBY_VIDEO
            ? DESKTOP_TEXT_SETTINGS_STANDBY_NO_VIDEO : DESKTOP_TEXT_SETTINGS_STANDBY_NO_PHOTOS));
        lv_obj_set_style_text_color(notice, C_INK_MUTED, 0);
        return;
    }
    for (size_t i = 0U; i < count; ++i) {
        const bool selected = s_standby_pending_mode == STANDBY_VIDEO
            ? s_standby_video_selected == i : s_standby_photo_selected[i];
        lv_obj_t *button = settings_button(s_standby_list, "", selected);
        lv_obj_set_width(button, LV_PCT(100));
        lv_obj_set_height(button, SETTINGS_BUTTON_HEIGHT);
        lv_obj_t *text_label = lv_obj_get_child(button, 0);
        lv_obj_set_width(text_label, LV_PCT(92));
        lv_label_set_long_mode(text_label, LV_LABEL_LONG_DOT);
        lv_obj_center(text_label);
        settings_standby_item_refresh(i);
        lv_obj_add_event_cb(button, settings_standby_item_cb, LV_EVENT_CLICKED,
                            (void *)(uintptr_t)i);
    }
}

/**
 * @brief Commit the selected standby mode and media preferences.
 * @param event LVGL event that triggered the callback.
 */
static void settings_standby_confirm_cb(lv_event_t *event)
{
    (void)event;
    if (settings_standby_selection_count() == 0U) return;
    s_standby_draft = *standby_prefs_get();
    s_standby_draft.mode = s_standby_pending_mode;
    if (s_standby_pending_mode == STANDBY_VIDEO) {
        const video_player_catalog_entry_t *entry = &s_standby_videos[s_standby_video_selected];
        s_standby_draft.video.source = strncmp(entry->path, "/sdcard/", 8U) == 0 ? 0U : 1U;
        snprintf(s_standby_draft.video.name, sizeof(s_standby_draft.video.name), "%s", entry->name);
    } else {
        s_standby_draft.photo_count = 0U;
        for (size_t i = 0U; i < s_standby_photo_catalog.count; ++i) {
            if (!s_standby_photo_selected[i]) continue;
            const photo_catalog_entry_t *entry = &s_standby_photo_catalog.entries[i];
            standby_media_t *media = &s_standby_draft.photos[s_standby_draft.photo_count++];
            media->source = entry->source == PHOTO_SOURCE_SD ? 0U : 1U;
            snprintf(media->name, sizeof(media->name), "%s", entry->name);
        }
    }
    if (standby_prefs_save(&s_standby_draft) != ESP_OK) {
        settings_toast(L(DESKTOP_TEXT_SETTINGS_APPLY_FAILED));
        return;
    }
    settings_standby_close();
    settings_standby_options_refresh();
}

static void settings_standby_list_ready(void)
{
    settings_standby_list_build();
    if (settings_standby_selection_count() > 0U) {
        lv_obj_remove_state(s_standby_confirm, LV_STATE_DISABLED);
    }
}

static void settings_standby_check_photo(lv_timer_t *timer)
{
    const photo_catalog_entry_t *entry = &s_standby_photo_catalog.entries[s_standby_checked++];
    lv_image_header_t header;
    if (media_catalog_image_header(entry, &header) &&
        photo_catalog_within_decode_budget(entry->lv_path, header.w, header.h)) {
        const standby_prefs_t *prefs = standby_prefs_get();
        for (size_t j = 0U; j < prefs->photo_count; ++j) {
            if (prefs->photos[j].source == (entry->source == PHOTO_SOURCE_SD ? 0U : 1U) &&
                strcmp(prefs->photos[j].name, entry->name) == 0) {
                s_standby_photo_selected[s_standby_displayable] = true;
                break;
            }
        }
        s_standby_photo_catalog.entries[s_standby_displayable++] = *entry;
    }
    if (s_standby_checked == s_standby_photo_catalog.count) {
        lv_timer_delete(timer);
        s_standby_header_timer = NULL;
        s_standby_photo_catalog.count = s_standby_displayable;
        settings_standby_list_ready();
    }
}

static void settings_standby_catalog_ready(const media_catalog_result_t *result)
{
    if (result == NULL) {
        settings_standby_list_ready();
        return;
    }
    if (s_standby_pending_mode == STANDBY_PHOTOS) {
        s_standby_photo_catalog = result->photos;
        if (s_standby_photo_catalog.count > 0U) {
            s_standby_checked = 0U;
            s_standby_displayable = 0U;
            s_standby_header_timer = lv_timer_create(settings_standby_check_photo, 30, NULL);
            if (s_standby_header_timer != NULL) return;
            s_standby_photo_catalog.count = 0U;
        }
    } else {
        s_standby_video_count = result->videos.count;
        memcpy(s_standby_videos, result->videos.entries,
               s_standby_video_count * sizeof(*s_standby_videos));
        s_standby_video_selected = s_standby_video_count;
        const standby_media_t *saved = &standby_prefs_get()->video;
        for (size_t i = 0U; i < s_standby_video_count; ++i) {
            const bool sd = strncmp(s_standby_videos[i].path, "/sdcard/", 8U) == 0;
            if (saved->source == (sd ? 0U : 1U) && strcmp(saved->name, s_standby_videos[i].name) == 0)
                s_standby_video_selected = i;
        }
    }
    settings_standby_list_ready();
}

static void settings_standby_open(standby_mode_t mode)
{
    settings_standby_close();
    s_standby_pending_mode = mode;
    s_standby_video_count = 0U;
    s_standby_photo_catalog.count = 0U;
    memset(s_standby_photo_selected, 0, sizeof(s_standby_photo_selected));
    lv_obj_t *layer = lv_display_get_layer_top(lv_obj_get_display(s_settings_parent));
    s_standby_overlay = lv_obj_create(layer);
    lv_obj_remove_style_all(s_standby_overlay);
    lv_obj_set_style_text_font(s_standby_overlay,
                              lv_obj_get_style_text_font(s_settings_parent, LV_PART_MAIN), 0);
    lv_obj_set_size(s_standby_overlay, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(s_standby_overlay, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_standby_overlay, LV_OPA_50, 0);
    lv_obj_add_flag(s_standby_overlay, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *card = lv_obj_create(s_standby_overlay);
    lv_obj_set_size(card, LV_PCT(72), LV_PCT(80));
    lv_obj_center(card);
    if (DESKTOP_THEME_TECH) {
        settings_style_card(card);
    } else {
        lv_obj_set_style_bg_color(card, C_SURFACE, 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    }
    lv_obj_set_style_pad_all(card, SETTINGS_ROW_PAD, 0);
    lv_obj_set_style_pad_row(card, SETTINGS_ROW_GAP, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *title = lv_label_create(card);
    lv_label_set_text(title, L(mode == STANDBY_VIDEO ? DESKTOP_TEXT_SETTINGS_STANDBY_SELECT_VIDEO
                                                   : DESKTOP_TEXT_SETTINGS_STANDBY_SELECT_PHOTOS));
    lv_obj_set_style_text_color(title, C_INK, 0);
    s_standby_list = lv_obj_create(card);
    lv_obj_remove_style_all(s_standby_list);
    lv_obj_set_width(s_standby_list, LV_PCT(100));
    lv_obj_set_flex_grow(s_standby_list, 1);
    lv_obj_set_style_pad_row(s_standby_list, SETTINGS_ROW_GAP, 0);
    lv_obj_set_flex_flow(s_standby_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(s_standby_list, LV_DIR_VER);
    lv_obj_t *spinner = lv_spinner_create(s_standby_list);
    lv_obj_set_size(spinner, 32, 32);
    lv_obj_t *footer = lv_obj_create(card);
    lv_obj_remove_style_all(footer);
    lv_obj_set_size(footer, LV_PCT(100), SETTINGS_BUTTON_HEIGHT);
    lv_obj_set_flex_flow(footer, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(footer, SETTINGS_ROW_GAP, 0);
    lv_obj_t *cancel = settings_button(footer, L(DESKTOP_TEXT_SETTINGS_STANDBY_CANCEL), false);
    lv_obj_set_flex_grow(cancel, 1);
    lv_obj_set_height(cancel, SETTINGS_BUTTON_HEIGHT);
    lv_obj_add_event_cb(cancel, settings_standby_cancel_cb, LV_EVENT_CLICKED, NULL);
    s_standby_confirm = settings_button(footer, L(DESKTOP_TEXT_SETTINGS_STANDBY_CONFIRM), true);
    lv_obj_set_flex_grow(s_standby_confirm, 1);
    lv_obj_set_height(s_standby_confirm, SETTINGS_BUTTON_HEIGHT);
    lv_obj_add_event_cb(s_standby_confirm, settings_standby_confirm_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_state(s_standby_confirm, LV_STATE_DISABLED);
    media_catalog_load(mode == STANDBY_PHOTOS ? MEDIA_CATALOG_PHOTOS : MEDIA_CATALOG_VIDEOS,
                       settings_standby_catalog_ready);
}

static void settings_standby_mode_cb(lv_event_t *event)
{
    const uint32_t index = lv_buttonmatrix_get_selected_button(lv_event_get_target_obj(event));
    if (index >= sizeof(s_standby_mode_labels) / sizeof(s_standby_mode_labels[0])) return;
    const standby_mode_t mode = (standby_mode_t)index;
    if (mode == STANDBY_CLOCK || mode == STANDBY_PCMONITOR) {
        s_standby_draft = *standby_prefs_get();
        s_standby_draft.mode = mode;
        if (standby_prefs_save(&s_standby_draft) != ESP_OK)
            settings_toast(L(DESKTOP_TEXT_SETTINGS_APPLY_FAILED));
        settings_standby_options_refresh();
    } else {
        settings_standby_open(mode);
    }
}

static void settings_standby_interval_cb(lv_event_t *event)
{
    const size_t index = lv_buttonmatrix_get_selected_button(lv_event_get_target_obj(event));
    if (index >= 4U) return;
    s_standby_draft = *standby_prefs_get();
    s_standby_draft.photo_interval_seconds = s_standby_intervals[index];
    if (standby_prefs_save(&s_standby_draft) != ESP_OK)
        settings_toast(L(DESKTOP_TEXT_SETTINGS_APPLY_FAILED));
    settings_standby_interval_refresh();
}

static void build_standby_rows(lv_obj_t *parent)
{
    enum {
        MODE_COUNT = sizeof(s_standby_mode_labels) / sizeof(s_standby_mode_labels[0]),
        INTERVAL_COUNT = sizeof(s_standby_intervals) / sizeof(s_standby_intervals[0]),
    };
    static const char *modes[MODE_COUNT + 1];
    static char interval_text[INTERVAL_COUNT][12];
    static const char *intervals[INTERVAL_COUNT + 1];
    for (size_t i = 0; i < MODE_COUNT; ++i) modes[i] = L(s_standby_mode_labels[i]);
    for (size_t i = 0; i < INTERVAL_COUNT; ++i) {
        snprintf(interval_text[i], sizeof(interval_text[i]), L(DESKTOP_TEXT_SETTINGS_STANDBY_INTERVAL_VALUE),
                 (unsigned)s_standby_intervals[i]);
        intervals[i] = interval_text[i];
    }
    modes[MODE_COUNT] = "";
    intervals[INTERVAL_COUNT] = "";
    lv_obj_t *row = settings_row(parent, L(DESKTOP_TEXT_SETTINGS_STANDBY));
    s_standby_options = settings_choice_row(row, modes, settings_standby_mode_cb);
    settings_standby_options_refresh();

    row = settings_row(parent, L(DESKTOP_TEXT_SETTINGS_STANDBY_INTERVAL));
    s_standby_interval_options = settings_choice_row(row, intervals, settings_standby_interval_cb);
    settings_standby_interval_refresh();
}

static void spectrum_lines_switch_cb(lv_event_t *event)
{
    lv_obj_t *sw = lv_event_get_target_obj(event);
    if (sw == NULL) {
        return;
    }
    const bool visible = lv_obj_has_state(sw, LV_STATE_CHECKED);
    if (spectrum_prefs_save_lines(visible) != ESP_OK) {
        settings_toast(L(DESKTOP_TEXT_SETTINGS_APPLY_FAILED));
    }
}

#if CONFIG_BATTERY_MONITOR_ENABLED
static void battery_display_switch_cb(lv_event_t *event)
{
    lv_obj_t *sw = lv_event_get_target_obj(event);
    const battery_display_field_t field = (battery_display_field_t)(uintptr_t)lv_event_get_user_data(event);
    const bool visible = lv_obj_has_state(sw, LV_STATE_CHECKED);
    if (battery_display_set_visible(field, visible) != ESP_OK) {
        settings_switch_set(sw, field == BATTERY_DISPLAY_CHARGE_ICON
                                    ? battery_display_show_icon() : battery_display_show_percent());
        settings_toast(L(DESKTOP_TEXT_SETTINGS_APPLY_FAILED));
        return;
    }
    desktop_ui_refresh_battery();
}

static void build_battery_display_row(lv_obj_t *parent, desktop_text_key_t key,
                                      battery_display_field_t field, bool visible)
{
    lv_obj_t *row = settings_row(parent, L(key));
    lv_obj_set_height(row, SETTINGS_ROW_HEIGHT_INLINE);
    lv_obj_t *sw = settings_row_switch(row, visible);
    lv_obj_align(sw, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_event_cb(sw, battery_display_switch_cb, LV_EVENT_VALUE_CHANGED, (void *)(uintptr_t)field);
}

static void battery_keyboard_close(lv_event_t *event)
{
    (void)event;
    lv_keyboard_set_textarea(s_battery_calibration.keyboard, NULL);
    lv_obj_set_hidden(s_battery_calibration.keyboard, true);
    lv_obj_center(s_battery_calibration.card);
}

static void battery_keyboard_open(lv_event_t *event)
{
    lv_keyboard_set_textarea(s_battery_calibration.keyboard, lv_event_get_target_obj(event));
    lv_obj_align(s_battery_calibration.card, LV_ALIGN_TOP_MID, 0, 10);
    lv_obj_set_hidden(s_battery_calibration.keyboard, false);
}

static void battery_overlay_close(lv_event_t *event)
{
    (void)event;
    battery_keyboard_close(NULL);
    lv_obj_set_hidden(s_battery_calibration.overlay, true);
}

static void battery_calibration_status(desktop_text_key_t key, lv_color_t color)
{
    lv_label_set_text_fmt(s_battery_calibration.status, L(key),
                          BATTERY_CALIBRATION_MIN_MV, BATTERY_CALIBRATION_MAX_MV);
    lv_obj_set_style_text_color(s_battery_calibration.status, color, 0);
}

static void build_battery_overlay(lv_obj_t *parent);

static void battery_overlay_open(lv_event_t *event)
{
    (void)event;
    if (s_battery_calibration.overlay == NULL) {
        build_battery_overlay(s_settings_parent);
    }
    const battery_calibration_t calibration = battery_service_get_calibration();
    char minimum[12] = "";
    char maximum[12] = "";
    if (calibration.minimum_mv != 0) {
        snprintf(minimum, sizeof(minimum), "%d", calibration.minimum_mv);
        snprintf(maximum, sizeof(maximum), "%d", calibration.maximum_mv);
    }
    lv_textarea_set_text(s_battery_calibration.minimum, minimum);
    lv_textarea_set_text(s_battery_calibration.maximum, maximum);

    const battery_snapshot_t state = battery_service_get_snapshot();
    if (state.cell_mv > 0) {
        lv_label_set_text_fmt(s_battery_calibration.voltage, "BAT+ %d mV", state.cell_mv);
    } else {
        lv_label_set_text(s_battery_calibration.voltage, "BAT+ -- mV");
    }
    battery_calibration_status(DESKTOP_TEXT_SETTINGS_BATTERY_RANGE, C_INK_MUTED);
    lv_obj_set_hidden(s_battery_calibration.overlay, false);
    lv_obj_move_foreground(s_battery_calibration.overlay);
}

static void battery_calibration_apply(lv_event_t *event)
{
    const bool factory = lv_event_get_user_data(event) != NULL;
    const lv_color_t error = DESKTOP_THEME_COLOR(0xA62C2C, MONITOR_AMBER);
    battery_calibration_t calibration = {0};
    if (!factory) {
        calibration.minimum_mv = atoi(lv_textarea_get_text(s_battery_calibration.minimum));
        calibration.maximum_mv = atoi(lv_textarea_get_text(s_battery_calibration.maximum));
        if (calibration.minimum_mv < BATTERY_CALIBRATION_MIN_MV ||
            calibration.maximum_mv > BATTERY_CALIBRATION_MAX_MV ||
            calibration.minimum_mv >= calibration.maximum_mv) {
            battery_calibration_status(DESKTOP_TEXT_SETTINGS_BATTERY_INVALID, error);
            return;
        }
    }
    if (battery_service_set_calibration(calibration) != ESP_OK) {
        lv_label_set_text(s_battery_calibration.status, L(DESKTOP_TEXT_SETTINGS_APPLY_FAILED));
        lv_obj_set_style_text_color(s_battery_calibration.status, error, 0);
        return;
    }
    desktop_ui_refresh_battery();
    battery_overlay_close(NULL);
    settings_toast(L(factory ? DESKTOP_TEXT_SETTINGS_BATTERY_RESTORED : DESKTOP_TEXT_SETTINGS_BATTERY_SAVED));
}

static lv_obj_t *battery_voltage_field(lv_obj_t *parent, desktop_text_key_t key)
{
    lv_obj_t *column = lv_obj_create(parent);
    lv_obj_remove_style_all(column);
    lv_obj_set_height(column, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(column, 1);
    lv_obj_set_flex_flow(column, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(column, 4, 0);
    lv_obj_set_scrollable(column, false);

    lv_obj_t *label = lv_label_create(column);
    lv_label_set_text(label, L(key));
    lv_obj_set_style_text_color(label, C_INK, 0);

    lv_obj_t *field = lv_textarea_create(column);
    lv_obj_set_style_text_font(field, lv_obj_get_style_text_font(column, LV_PART_MAIN), 0);
    lv_obj_set_style_text_color(field, C_INK, LV_PART_MAIN);
    lv_obj_set_style_text_color(field, C_INK_MUTED, LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_bg_color(field, C_CANVAS, LV_PART_MAIN);
    lv_obj_set_style_border_color(field, C_DIVIDER, LV_PART_MAIN);
    lv_obj_set_style_border_color(field, C_ACCENT, LV_STATE_FOCUSED);
    lv_obj_set_style_radius(field, SETTINGS_CARD_RADIUS, LV_PART_MAIN);
    lv_textarea_set_one_line(field, true);
    lv_obj_set_size(field, LV_PCT(100), SETTINGS_BUTTON_HEIGHT);
    lv_textarea_set_placeholder_text(field, "mV");
    lv_textarea_set_accepted_chars(field, "0123456789");
    lv_textarea_set_max_length(field, 4);
    lv_obj_add_event_cb(field, battery_keyboard_open, LV_EVENT_CLICKED, NULL);
    return field;
}

static lv_obj_t *battery_card_row(lv_obj_t *card, int32_t height)
{
    lv_obj_t *row = lv_obj_create(card);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), height);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, SETTINGS_ROW_GAP, 0);
    lv_obj_set_scrollable(row, false);
    return row;
}

static void build_battery_overlay(lv_obj_t *parent)
{
    lv_obj_t *overlay = settings_overlay_create(parent, LV_OPA_60);
    s_battery_calibration.overlay = overlay;

    lv_obj_t *card = lv_obj_create(overlay);
    s_battery_calibration.card = card;
    lv_obj_remove_style_all(card);
    settings_style_card(card);
    lv_obj_set_size(card, SETTINGS_BATTERY_CARD_WIDTH, SETTINGS_BATTERY_CARD_HEIGHT);
    lv_obj_set_style_pad_all(card, SETTINGS_ROW_PAD, 0);
    lv_obj_set_style_pad_row(card, SETTINGS_ROW_GAP, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(card, false);
    lv_obj_center(card);

    lv_obj_t *heading = battery_card_row(card, SETTINGS_SECTION_TITLE_HEIGHT);
    lv_obj_t *title = lv_label_create(heading);
    lv_label_set_text(title, L(DESKTOP_TEXT_SETTINGS_BATTERY_CALIBRATION));
    lv_obj_set_style_text_color(title, C_ACCENT, 0);
    s_battery_calibration.voltage = lv_label_create(heading);
    lv_obj_set_style_text_color(s_battery_calibration.voltage, C_INK_MUTED, 0);

    lv_obj_t *fields = battery_card_row(card, LV_SIZE_CONTENT);
    s_battery_calibration.minimum = battery_voltage_field(fields, DESKTOP_TEXT_SETTINGS_BATTERY_MINIMUM);
    s_battery_calibration.maximum = battery_voltage_field(fields, DESKTOP_TEXT_SETTINGS_BATTERY_MAXIMUM);
    s_battery_calibration.status = lv_label_create(card);
    lv_obj_set_size(s_battery_calibration.status, LV_PCT(100), SETTINGS_SECTION_TITLE_HEIGHT);

    lv_obj_t *actions = battery_card_row(card, SETTINGS_BUTTON_HEIGHT);
    lv_obj_t *cancel = settings_button(actions, L(DESKTOP_TEXT_SETTINGS_STANDBY_CANCEL), false);
    lv_obj_t *reset = settings_button(actions, L(DESKTOP_TEXT_SETTINGS_BATTERY_FACTORY), false);
    lv_obj_t *save = settings_button(actions, L(DESKTOP_TEXT_SETTINGS_BATTERY_SAVE), true);
    lv_obj_set_height(cancel, LV_PCT(100));
    lv_obj_set_height(reset, LV_PCT(100));
    lv_obj_set_height(save, LV_PCT(100));
    lv_obj_set_flex_grow(cancel, 1);
    lv_obj_set_flex_grow(reset, 2);
    lv_obj_set_flex_grow(save, 1);
    lv_obj_add_event_cb(cancel, battery_overlay_close, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(reset, battery_calibration_apply, LV_EVENT_CLICKED, reset);
    lv_obj_add_event_cb(save, battery_calibration_apply, LV_EVENT_CLICKED, NULL);

    lv_obj_t *keyboard = lv_keyboard_create(overlay);
    s_battery_calibration.keyboard = keyboard;
    lv_keyboard_set_mode(keyboard, LV_KEYBOARD_MODE_NUMBER);
    lv_obj_set_size(keyboard, SETTINGS_BATTERY_CARD_WIDTH, SETTINGS_BATTERY_KEYBOARD_HEIGHT);
    lv_obj_align(keyboard, LV_ALIGN_BOTTOM_MID, 0, -6);
    desktop_theme_style_keyboard(keyboard);
    lv_obj_set_hidden(keyboard, true);
    lv_obj_add_event_cb(keyboard, battery_keyboard_close, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(keyboard, battery_keyboard_close, LV_EVENT_CANCEL, NULL);
}

static void build_battery_calibration_row(lv_obj_t *parent)
{
    lv_obj_t *row = settings_row(parent, L(DESKTOP_TEXT_SETTINGS_BATTERY_CALIBRATION));
    lv_obj_set_height(row, SETTINGS_ROW_HEIGHT_INLINE);
    lv_obj_set_clickable(row, true);
    lv_obj_add_event_cb(row, battery_overlay_open, LV_EVENT_CLICKED, NULL);
    lv_obj_t *arrow = settings_row_value(row);
    lv_label_set_text(arrow, LV_SYMBOL_RIGHT);
    lv_obj_set_style_text_font(arrow, lv_font_get_default(), 0);
    lv_obj_set_style_text_color(arrow, C_ACCENT, 0);
    lv_obj_align(arrow, LV_ALIGN_RIGHT_MID, 0, 0);
}
#endif

static void settings_theme_option_cb(lv_event_t *event)
{
    const desktop_theme_t theme = (desktop_theme_t)(uintptr_t)lv_event_get_user_data(event);
    if (theme != desktop_theme_get() && s_theme_cb != NULL && s_theme_cb(theme)) {
        s_theme_resume_pending = true;
    }
}

static void build_appearance_page(lv_obj_t *parent)
{
    lv_obj_t *theme_row = settings_row(parent, L(DESKTOP_TEXT_SETTINGS_THEME));
    const desktop_theme_t theme = desktop_theme_get();
    lv_obj_t *default_button = settings_button(theme_row, L(DESKTOP_TEXT_SETTINGS_THEME_DEFAULT),
                                               theme == DESKTOP_THEME_DEFAULT);
    lv_obj_set_size(default_button, LV_PCT(SETTINGS_BUTTON_PERCENT), SETTINGS_BUTTON_HEIGHT);
    lv_obj_align(default_button, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_add_event_cb(default_button, settings_theme_option_cb, LV_EVENT_CLICKED,
                        (void *)(uintptr_t)DESKTOP_THEME_DEFAULT);
    lv_obj_t *tech_button = settings_button(theme_row, L(DESKTOP_TEXT_SETTINGS_THEME_TECH),
                                            theme == DESKTOP_THEME_TECH_STYLE);
    lv_obj_set_size(tech_button, LV_PCT(SETTINGS_BUTTON_PERCENT), SETTINGS_BUTTON_HEIGHT);
    lv_obj_align(tech_button, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    lv_obj_add_event_cb(tech_button, settings_theme_option_cb, LV_EVENT_CLICKED,
                        (void *)(uintptr_t)DESKTOP_THEME_TECH_STYLE);

    lv_obj_t *backlight_row = settings_row(parent, L(DESKTOP_TEXT_SETTINGS_BRIGHTNESS));
    lv_obj_set_height(backlight_row, SETTINGS_ROW_HEIGHT_COMPACT);
    s_backlight_value = settings_row_value(backlight_row);
    const uint8_t backlight = display_backlight_get();
    const int32_t backlight_level = backlight > 0U ? (int32_t)backlight
                                                  : (int32_t)DISPLAY_BACKLIGHT_DEFAULT_PERCENT;
    s_backlight_slider = settings_row_slider(backlight_row, (int32_t)DISPLAY_BACKLIGHT_MIN_PERCENT,
                                             (int32_t)DISPLAY_BACKLIGHT_MAX_PERCENT, backlight_level);
    settings_percent_label_set(s_backlight_value, backlight_level);
    lv_obj_add_event_cb(s_backlight_slider, backlight_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(s_backlight_slider, backlight_slider_cb, LV_EVENT_RELEASED, NULL);

    lv_obj_t *lines_row = settings_row(parent, L(DESKTOP_TEXT_SETTINGS_SPECTRUM_LINES));
    lv_obj_set_height(lines_row, SETTINGS_ROW_HEIGHT_INLINE);
    bool lines_visible = true;
    (void)spectrum_prefs_load_lines(&lines_visible);
    lv_obj_t *lines_switch = settings_row_switch(lines_row, lines_visible);
    lv_obj_align(lines_switch, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_event_cb(lines_switch, spectrum_lines_switch_cb, LV_EVENT_VALUE_CHANGED, NULL);
}

static void build_sound_page(lv_obj_t *parent)
{
    uint8_t level = 0U;
    bool muted = false;
    const bool volume_known = music_player_service_get_volume(&level, &muted) == ESP_OK;
    lv_obj_t *volume_row = settings_row(parent, L(DESKTOP_TEXT_SETTINGS_VOLUME));
    lv_obj_set_height(volume_row, SETTINGS_ROW_HEIGHT_COMPACT);
    s_volume_value = settings_row_value(volume_row);
    s_volume_slider = settings_row_slider(volume_row, SETTINGS_VOLUME_MIN, SETTINGS_VOLUME_MAX,
                                          volume_known ? (int32_t)level : 0);
    settings_percent_label_set(s_volume_value, volume_known ? (int32_t)level : 0);
    lv_obj_add_event_cb(s_volume_slider, volume_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(s_volume_slider, volume_slider_cb, LV_EVENT_RELEASED, NULL);

    lv_obj_t *mute_row = settings_row(parent, L(DESKTOP_TEXT_SETTINGS_MUTE));
    lv_obj_set_height(mute_row, SETTINGS_ROW_HEIGHT_INLINE);
    s_mute_switch = settings_row_switch(mute_row, volume_known && muted);
    lv_obj_align(s_mute_switch, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_event_cb(s_mute_switch, mute_switch_cb, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t *bt_row = settings_row(parent, L(DESKTOP_TEXT_SETTINGS_BLUETOOTH));
    lv_obj_set_height(bt_row, SETTINGS_ROW_HEIGHT_INLINE);
    s_bt_switch = settings_row_switch(bt_row, music_player_service_get_bt_power());
    lv_obj_align(s_bt_switch, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_event_cb(s_bt_switch, bt_power_switch_cb, LV_EVENT_VALUE_CHANGED, NULL);
}

static void build_power_page(lv_obj_t *parent)
{
    build_sleep_row(parent);
    build_standby_rows(parent);
#if CONFIG_BATTERY_MONITOR_ENABLED
    build_battery_display_row(parent, DESKTOP_TEXT_SETTINGS_SHOW_CHARGE_ICON,
                              BATTERY_DISPLAY_CHARGE_ICON, battery_display_show_icon());
    build_battery_display_row(parent, DESKTOP_TEXT_SETTINGS_SHOW_BATTERY_PERCENT,
                              BATTERY_DISPLAY_PERCENT, battery_display_show_percent());
    build_battery_calibration_row(parent);
#endif
}

/**
 * @brief Request a font change and desktop rebuild.
 * @param event LVGL event that triggered the callback.
 */
static void settings_font_option_cb(lv_event_t *event)
{
    const size_t index = (size_t)(uintptr_t)lv_event_get_user_data(event);
    const char *chosen = NULL;
    if (index > 0U) {
        if (index > s_font_name_count) {
            return;
        }
        chosen = s_font_names[index - 1U];
    }

    if (s_font_cb != NULL) {
        s_font_cb(chosen);
    }
}

static void settings_font_options_build(lv_obj_t *container)
{
    if (container == NULL) {
        return;
    }
    lv_obj_clean(container);

    const char *selected = desktop_font_selected_sd();
    lv_obj_t *builtin = settings_button(container, L(DESKTOP_TEXT_SETTINGS_FONT_BUILTIN),
                                        selected == NULL);
    lv_obj_set_width(builtin, LV_PCT(100));
    lv_obj_set_height(builtin, SETTINGS_BUTTON_HEIGHT);
    lv_obj_add_event_cb(builtin, settings_font_option_cb, LV_EVENT_CLICKED, NULL);

    s_font_name_count = desktop_font_scan_sd(s_font_names, DESKTOP_FONT_SD_LIST_MAX);
    for (size_t i = 0; i < s_font_name_count; ++i) {
        lv_obj_t *button = settings_button(
            container, s_font_names[i],
            selected != NULL && strcmp(selected, s_font_names[i]) == 0);
        lv_obj_set_width(button, LV_PCT(100));
        lv_obj_set_height(button, SETTINGS_BUTTON_HEIGHT);
        lv_obj_add_event_cb(button, settings_font_option_cb, LV_EVENT_CLICKED,
                            (void *)(uintptr_t)(i + 1U));
    }

    if (s_font_name_count == 0U) {
        lv_obj_t *notice = lv_label_create(container);
        lv_label_set_text(notice, L(DESKTOP_TEXT_SETTINGS_FONT_EMPTY));
        lv_obj_set_style_text_color(notice, C_INK_MUTED, 0);
        lv_obj_set_width(notice, LV_PCT(100));
        lv_label_set_long_mode(notice, LV_LABEL_LONG_WRAP);
    }
}

static void build_font_overlay(lv_obj_t *parent);

static void settings_font_row_cb(lv_event_t *event)
{
    LV_UNUSED(event);
    if (s_font_overlay == NULL) {
        build_font_overlay(s_settings_parent);
    }
    settings_font_options_build(s_font_list);
    lv_obj_remove_flag(s_font_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_font_overlay);
}

static void settings_font_overlay_cb(lv_event_t *event)
{
    if (lv_event_get_target_obj(event) != s_font_overlay) {
        return;
    }
    lv_obj_add_flag(s_font_overlay, LV_OBJ_FLAG_HIDDEN);
}

static void build_font_row(lv_obj_t *parent)
{
    lv_obj_t *row = settings_row(parent, L(DESKTOP_TEXT_SETTINGS_FONT));
    lv_obj_set_height(row, SETTINGS_ROW_HEIGHT_INLINE);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(row, settings_font_row_cb, LV_EVENT_CLICKED, NULL);

    const char *selected = desktop_font_selected_sd();
    lv_obj_t *value = settings_row_value(row);
    lv_obj_set_width(value, LV_PCT(60));
    lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_long_mode(value, LV_LABEL_LONG_DOT);
    lv_label_set_text(value, selected != NULL ? selected : L(DESKTOP_TEXT_SETTINGS_FONT_BUILTIN));
    lv_obj_align(value, LV_ALIGN_RIGHT_MID, 0, 0);
}

static void build_font_overlay(lv_obj_t *parent)
{
    s_font_overlay = settings_overlay_create(parent, LV_OPA_50);
    lv_obj_add_event_cb(s_font_overlay, settings_font_overlay_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *card = lv_obj_create(s_font_overlay);
    lv_obj_remove_style_all(card);
    settings_style_card(card);
    lv_obj_set_style_pad_all(card, SETTINGS_ROW_PAD, 0);
    lv_obj_set_style_pad_row(card, SETTINGS_ROW_GAP, 0);
    lv_obj_set_size(card, LV_PCT(SETTINGS_FONT_CARD_WIDTH_PERCENT),
                    LV_PCT(SETTINGS_FONT_CARD_HEIGHT_PERCENT));
    lv_obj_center(card);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);

    lv_obj_t *title = lv_label_create(card);
    lv_label_set_text(title, L(DESKTOP_TEXT_SETTINGS_FONT_SELECT));
    lv_obj_set_style_text_color(title, C_INK, 0);
    lv_obj_set_height(title, LV_SIZE_CONTENT);

    s_font_list = lv_obj_create(card);
    lv_obj_remove_style_all(s_font_list);
    lv_obj_set_style_bg_opa(s_font_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(s_font_list, 0, 0);
    lv_obj_set_style_pad_row(s_font_list, SETTINGS_FONT_OPTION_GAP, 0);
    lv_obj_set_width(s_font_list, LV_PCT(100));
    lv_obj_set_flex_grow(s_font_list, 1);
    lv_obj_set_flex_flow(s_font_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(s_font_list, LV_DIR_VER);
}

static void settings_time_source_build(lv_obj_t *container);

/**
 * @brief Request synchronization through the shared network time service.
 * @param event LVGL event that triggered the callback.
 */
static void settings_time_sync_cb(lv_event_t *event)
{
    LV_UNUSED(event);
    const esp_err_t started = time_service_request_sync();
    if (started == ESP_ERR_INVALID_STATE) {
        settings_toast(L(DESKTOP_TEXT_SETTINGS_TIME_SYNC_OFFLINE));
        return;
    }
    settings_toast(started == ESP_OK ? L(DESKTOP_TEXT_SETTINGS_TIME_SYNC_STARTED)
                                     : L(DESKTOP_TEXT_SETTINGS_APPLY_FAILED));
}

static void settings_time_source_cb(lv_event_t *event)
{
    const time_source_t source = (time_source_t)(uintptr_t)lv_event_get_user_data(event);
    const esp_err_t applied = time_service_set_time_source(source);

    settings_time_source_build(s_time_source_options);
    if (applied != ESP_OK) {
        settings_toast(source == TIME_SOURCE_RTC
                           ? L(DESKTOP_TEXT_SETTINGS_TIME_SOURCE_RTC_FAILED)
                           : L(DESKTOP_TEXT_SETTINGS_APPLY_FAILED));
        return;
    }
    char message[64];
    snprintf(message, sizeof(message), L(DESKTOP_TEXT_SETTINGS_TIME_SOURCE_SET),
             source == TIME_SOURCE_RTC ? L(DESKTOP_TEXT_SETTINGS_TIME_SOURCE_RTC)
                                       : L(DESKTOP_TEXT_SETTINGS_TIME_SOURCE_INTERNAL));
    settings_toast(message);
}

static void settings_time_source_build(lv_obj_t *container)
{
    if (container == NULL) {
        return;
    }
    lv_obj_clean(container);
    time_source_t current = TIME_SOURCE_DEFAULT;
    (void)time_service_get_time_source(&current);
    static const desktop_text_key_t keys[] = {
        DESKTOP_TEXT_SETTINGS_TIME_SOURCE_INTERNAL,
        DESKTOP_TEXT_SETTINGS_TIME_SOURCE_RTC,
    };
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
        lv_obj_t *button = settings_button(container, L(keys[i]), (time_source_t)i == current);
        lv_obj_set_flex_grow(button, 1);
        lv_obj_set_height(button, SETTINGS_BUTTON_HEIGHT);
        lv_obj_add_event_cb(button, settings_time_source_cb, LV_EVENT_CLICKED,
                            (void *)(uintptr_t)i);
    }
}

static void build_time_rows(lv_obj_t *parent)
{
    lv_obj_t *sync_row = settings_row(parent, L(DESKTOP_TEXT_SETTINGS_TIME_SYNC));
    lv_obj_t *sync_button = settings_button(sync_row, L(DESKTOP_TEXT_SETTINGS_TIME_SYNC_NOW), false);
    lv_obj_set_size(sync_button, LV_PCT(100), SETTINGS_BUTTON_HEIGHT);
    lv_obj_align(sync_button, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_add_event_cb(sync_button, settings_time_sync_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *source_row = settings_row(parent, L(DESKTOP_TEXT_SETTINGS_TIME_SOURCE));
    s_time_source_options = lv_obj_create(source_row);
    lv_obj_remove_style_all(s_time_source_options);
    lv_obj_set_style_bg_opa(s_time_source_options, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(s_time_source_options, 0, 0);
    lv_obj_set_style_pad_column(s_time_source_options, SETTINGS_SLEEP_OPTION_GAP, 0);
    lv_obj_set_size(s_time_source_options, LV_PCT(100), SETTINGS_BUTTON_HEIGHT);
    lv_obj_align(s_time_source_options, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_flex_flow(s_time_source_options, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_time_source_options, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(s_time_source_options, LV_OBJ_FLAG_SCROLLABLE);
    settings_time_source_build(s_time_source_options);
}

static void build_language_page(lv_obj_t *parent)
{
    lv_obj_t *language_row = settings_row(parent, L(DESKTOP_TEXT_SETTINGS_LANGUAGE));
    const desktop_language_t current = desktop_language_current();
    const bool chinese = desktop_language_chinese_available();
    lv_obj_t *english = settings_button(language_row, L(DESKTOP_TEXT_SETTINGS_LANGUAGE_ENGLISH),
                                       current == DESKTOP_LANGUAGE_ENGLISH);
    lv_obj_set_size(english, LV_PCT(SETTINGS_BUTTON_PERCENT), SETTINGS_BUTTON_HEIGHT);
    lv_obj_align(english, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_add_event_cb(english, language_button_cb, LV_EVENT_CLICKED,
                        (void *)(uintptr_t)DESKTOP_LANGUAGE_ENGLISH);

    if (chinese) {
        lv_obj_t *chinese_button =
            settings_button(language_row, L(DESKTOP_TEXT_SETTINGS_LANGUAGE_CHINESE),
                            current == DESKTOP_LANGUAGE_CHINESE);
        lv_obj_set_size(chinese_button, LV_PCT(SETTINGS_BUTTON_PERCENT), SETTINGS_BUTTON_HEIGHT);
        lv_obj_align(chinese_button, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
        lv_obj_add_event_cb(chinese_button, language_button_cb, LV_EVENT_CLICKED,
                            (void *)(uintptr_t)DESKTOP_LANGUAGE_CHINESE);
    } else {
        lv_obj_set_height(language_row, SETTINGS_ROW_HEIGHT_LANGUAGE_NOTICE);
        lv_obj_set_width(english, LV_PCT(100));
        lv_obj_align(english, LV_ALIGN_BOTTOM_LEFT, 0, 0);

        lv_obj_t *notice = lv_label_create(language_row);
        lv_label_set_text(notice, L(DESKTOP_TEXT_SETTINGS_LANGUAGE_ENGLISH_ONLY));
        lv_obj_set_style_text_color(notice, C_INK_MUTED, 0);
        lv_obj_set_width(notice, LV_PCT(100));
        lv_label_set_long_mode(notice, LV_LABEL_LONG_WRAP);
        lv_obj_align(notice, LV_ALIGN_TOP_LEFT, 0, 24);
    }

    build_font_row(parent);
}

typedef struct {
    uint8_t bit;
    desktop_text_key_t label_key;
} settings_weather_field_t;

static const settings_weather_field_t s_weather_field_defs[SETTINGS_WEATHER_FIELD_COUNT] = {
    {WEATHER_FIELD_PLACE, DESKTOP_TEXT_SETTINGS_WEATHER_PLACE},
    {WEATHER_FIELD_CONDITION_ICON, DESKTOP_TEXT_SETTINGS_WEATHER_CONDITION_ICON},
    {WEATHER_FIELD_CONDITION_TEXT, DESKTOP_TEXT_SETTINGS_WEATHER_CONDITION_TEXT},
    {WEATHER_FIELD_TEMPERATURE, DESKTOP_TEXT_SETTINGS_WEATHER_TEMPERATURE},
    {WEATHER_FIELD_HUMIDITY, DESKTOP_TEXT_SETTINGS_WEATHER_HUMIDITY},
    {WEATHER_FIELD_WIND_ARROW, DESKTOP_TEXT_SETTINGS_WEATHER_WIND_ARROW},
    {WEATHER_FIELD_WIND_TEXT, DESKTOP_TEXT_SETTINGS_WEATHER_WIND_TEXT},
    {WEATHER_FIELD_WIND_SPEED, DESKTOP_TEXT_SETTINGS_WEATHER_WIND_SPEED},
};

static void settings_weather_fields_build(lv_obj_t *container);

static void settings_weather_field_cb(lv_event_t *event)
{
    const uint8_t bit = (uint8_t)(uintptr_t)lv_event_get_user_data(event);
    weather_config_t config;
    if (weather_service_get_config(&config) != ESP_OK) {
        settings_toast(L(DESKTOP_TEXT_SETTINGS_APPLY_FAILED));
        return;
    }
    config.fields = (uint8_t)(config.fields ^ bit) & WEATHER_FIELD_ALL;
    if (weather_service_set_config(&config) != ESP_OK) {
        settings_toast(L(DESKTOP_TEXT_SETTINGS_APPLY_FAILED));
    }

    settings_weather_fields_build(s_weather_fields);
}

static void settings_weather_fields_build(lv_obj_t *container)
{
    if (container == NULL) {
        return;
    }
    lv_obj_clean(container);

    weather_config_t config;
    const uint8_t fields = weather_service_get_config(&config) == ESP_OK
                               ? config.fields
                               : (uint8_t)WEATHER_FIELD_ALL;
    for (size_t i = 0; i < SETTINGS_WEATHER_FIELD_COUNT; ++i) {
        lv_obj_t *button = settings_button(container, L(s_weather_field_defs[i].label_key),
                                           (fields & s_weather_field_defs[i].bit) != 0U);
        lv_obj_set_width(button, LV_PCT(SETTINGS_WEATHER_FIELD_WIDTH_PERCENT));
        lv_obj_set_height(button, SETTINGS_WEATHER_FIELD_HEIGHT);
        lv_obj_add_event_cb(button, settings_weather_field_cb, LV_EVENT_CLICKED,
                            (void *)(uintptr_t)s_weather_field_defs[i].bit);
    }
}

/**
 * @brief Build the local weather configuration URL from an available IPv4 address.
 * @param[out] out Buffer receiving the NUL-terminated URL.
 * @param capacity Buffer capacity in bytes.
 * @return true when an IPv4 address is available; false otherwise.
 */
static bool settings_weather_web_url(char *out, size_t capacity)
{
    char host[16] = {0};
    wifi_service_connection_info_t wifi = {0};
    if (wifi_service_get_connection_info(&wifi) && wifi.connected && wifi.ipv4[0] != '\0') {
        snprintf(host, sizeof(host), "%s", wifi.ipv4);
    } else {
        ethernet_service_status_t ethernet = {0};
        if (ethernet_service_get_status(&ethernet) == ESP_OK && ethernet.ip_valid) {
            (void)esp_ip4addr_ntoa(&ethernet.ip_info.ip, host, sizeof(host));
        }
    }
    if (host[0] == '\0') {
        return false;
    }
    snprintf(out, capacity, "http://%s/weather", host);
    return true;
}

static void settings_weather_overlay_cb(lv_event_t *event)
{
    if (lv_event_get_target_obj(event) != s_weather_overlay) {
        return;
    }
    lv_obj_add_flag(s_weather_overlay, LV_OBJ_FLAG_HIDDEN);
}

static void build_weather_overlay(lv_obj_t *parent);

static void settings_weather_web_cb(lv_event_t *event)
{
    LV_UNUSED(event);
    if (s_weather_overlay == NULL) {
        build_weather_overlay(s_settings_parent);
    }
    char url[SETTINGS_WEATHER_URL_MAX];
    const bool online = settings_weather_web_url(url, sizeof(url));
    if (s_weather_qr != NULL) {
        if (online) {
            (void)lv_qrcode_update(s_weather_qr, url, strlen(url));
        }

        lv_obj_set_flag(s_weather_qr, LV_OBJ_FLAG_HIDDEN, !online);
    }
    if (s_weather_url != NULL) {
        char text[SETTINGS_WEATHER_URL_MAX + 48];
        if (online) {
            snprintf(text, sizeof(text), L(DESKTOP_TEXT_SETTINGS_WEATHER_WEB_HINT), url);
        } else {
            snprintf(text, sizeof(text), "%s", L(DESKTOP_TEXT_SETTINGS_WEATHER_WEB_OFFLINE));
        }
        lv_label_set_text(s_weather_url, text);
    }
    lv_obj_remove_flag(s_weather_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_weather_overlay);
}

static void build_weather_overlay(lv_obj_t *parent)
{
    s_weather_overlay = settings_overlay_create(parent, LV_OPA_50);
    lv_obj_add_event_cb(s_weather_overlay, settings_weather_overlay_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *card = lv_obj_create(s_weather_overlay);
    lv_obj_remove_style_all(card);
    settings_style_card(card);
    lv_obj_set_style_pad_all(card, SETTINGS_ROW_PAD, 0);
    lv_obj_set_style_pad_row(card, SETTINGS_ROW_GAP, 0);

    lv_obj_set_size(card, SETTINGS_WEATHER_CARD_WIDTH, SETTINGS_WEATHER_CARD_HEIGHT);
    lv_obj_center(card);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    lv_obj_t *title = lv_label_create(card);
    lv_label_set_text(title, L(DESKTOP_TEXT_SETTINGS_WEATHER_WEB));
    lv_obj_set_style_text_color(title, C_INK, 0);
    lv_obj_set_height(title, LV_SIZE_CONTENT);

    s_weather_qr = lv_qrcode_create(card);
    lv_qrcode_set_size(s_weather_qr, SETTINGS_WEATHER_QR_SIZE);
    lv_qrcode_set_dark_color(s_weather_qr, DESKTOP_THEME_VALUE(C_INK, lv_color_black()));
    lv_qrcode_set_light_color(s_weather_qr, DESKTOP_THEME_VALUE(C_SURFACE, lv_color_white()));
    lv_qrcode_set_quiet_zone(s_weather_qr, true);

    s_weather_url = lv_label_create(card);
    lv_label_set_text(s_weather_url, "");
    lv_obj_set_style_text_color(s_weather_url, C_INK_MUTED, 0);
    lv_obj_set_width(s_weather_url, LV_PCT(100));
    lv_label_set_long_mode(s_weather_url, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_weather_url, LV_TEXT_ALIGN_CENTER, 0);
}

static void build_weather_page(lv_obj_t *parent)
{
    lv_obj_t *fields_row = settings_row(parent, L(DESKTOP_TEXT_SETTINGS_WEATHER_STATUS_BAR));
    lv_obj_set_height(fields_row, SETTINGS_ROW_HEIGHT_WEATHER);
    s_weather_fields = lv_obj_create(fields_row);
    lv_obj_remove_style_all(s_weather_fields);
    lv_obj_set_style_bg_opa(s_weather_fields, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(s_weather_fields, 0, 0);
    lv_obj_set_style_pad_column(s_weather_fields, SETTINGS_WEATHER_FIELD_GAP, 0);
    lv_obj_set_style_pad_row(s_weather_fields, SETTINGS_WEATHER_FIELD_GAP, 0);
    lv_obj_set_width(s_weather_fields, LV_PCT(100));
    lv_obj_set_height(s_weather_fields, SETTINGS_WEATHER_ROWS * SETTINGS_WEATHER_FIELD_HEIGHT +
                                             (SETTINGS_WEATHER_ROWS - 1) *
                                                 SETTINGS_WEATHER_FIELD_GAP);
    lv_obj_align(s_weather_fields, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_flex_flow(s_weather_fields, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(s_weather_fields, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    lv_obj_clear_flag(s_weather_fields, LV_OBJ_FLAG_SCROLLABLE);
    settings_weather_fields_build(s_weather_fields);

    lv_obj_t *web_row = settings_row(parent, L(DESKTOP_TEXT_SETTINGS_WEATHER_WEB));
    lv_obj_set_height(web_row, SETTINGS_ROW_HEIGHT_INLINE);
    lv_obj_add_flag(web_row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(web_row, settings_weather_web_cb, LV_EVENT_CLICKED, NULL);

    char url[SETTINGS_WEATHER_URL_MAX];
    const char *value = settings_weather_web_url(url, sizeof(url))
                            ? url
                            : L(DESKTOP_TEXT_SETTINGS_WEATHER_WEB_OFFLINE);
    lv_obj_t *value_label = settings_row_value(web_row);
    lv_obj_set_width(value_label, LV_PCT(70));
    lv_obj_set_style_text_align(value_label, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_long_mode(value_label, LV_LABEL_LONG_DOT);
    lv_label_set_text(value_label, value);
    lv_obj_align(value_label, LV_ALIGN_RIGHT_MID, 0, 0);
}

void app_settings_view_refresh_standby(void)
{
    settings_sleep_options_refresh();
    settings_standby_options_refresh();
    settings_standby_interval_refresh();
}

static void settings_clear_page_widgets(void)
{
    settings_standby_close();
    s_backlight_slider = NULL;
    s_backlight_value = NULL;
    s_volume_slider = NULL;
    s_volume_value = NULL;
    s_mute_switch = NULL;
    s_bt_switch = NULL;
    s_sleep_options = NULL;
    s_standby_options = NULL;
    s_standby_interval_options = NULL;
    s_time_source_options = NULL;
    if (s_font_overlay != NULL) {
        lv_obj_delete(s_font_overlay);
    }
    s_font_overlay = NULL;
    s_font_list = NULL;
    s_weather_fields = NULL;
    if (s_weather_overlay != NULL) {
        lv_obj_delete(s_weather_overlay);
    }
    s_weather_overlay = NULL;
    s_weather_qr = NULL;
    s_weather_url = NULL;
#if CONFIG_BATTERY_MONITOR_ENABLED
    if (s_battery_calibration.overlay != NULL) {
        lv_obj_delete(s_battery_calibration.overlay);
    }
    memset(&s_battery_calibration, 0, sizeof(s_battery_calibration));
#endif
    s_font_name_count = 0U;
}

typedef struct {
    desktop_text_key_t title;
    void (*build)(lv_obj_t *parent);
} settings_page_t;

static const settings_page_t s_settings_pages[] = {
    {DESKTOP_TEXT_SETTINGS_APPEARANCE, build_appearance_page},
    {DESKTOP_TEXT_SETTINGS_SOUND_BLUETOOTH, build_sound_page},
    {DESKTOP_TEXT_SETTINGS_POWER_STANDBY, build_power_page},
    {DESKTOP_TEXT_SETTINGS_LANGUAGE_FONT, build_language_page},
    {DESKTOP_TEXT_SETTINGS_TIME, build_time_rows},
    {DESKTOP_TEXT_SETTINGS_WEATHER, build_weather_page},
};

static void settings_show_page(const settings_page_t *page);

static uint32_t s_page_started;
static const char *s_pending_page;

static void settings_page_presented(lv_event_t *event)
{
    lv_display_remove_event_cb_with_user_data(lv_event_get_target(event), settings_page_presented, NULL);
    ESP_LOGI("settings", "page=%s total_ms=%" PRIu32, s_pending_page, lv_tick_elaps(s_page_started));
    s_pending_page = NULL;
}

static void settings_open_page_cb(lv_event_t *event)
{
    const settings_page_t *page = lv_event_get_user_data(event);
    s_page_started = lv_tick_get();
    settings_show_page(page);
    if (s_pending_page == NULL) {
        lv_display_add_event_cb(lv_obj_get_display(s_settings_parent), settings_page_presented,
                                LV_EVENT_REFR_READY, NULL);
    }
    s_pending_page = page == NULL ? "menu" : L(page->title);
}

static void settings_draw_category_arrow(lv_event_t *event)
{
    lv_area_t area;
    lv_obj_get_content_coords(lv_event_get_target_obj(event), &area);
    lv_draw_label_dsc_t glyph;
    lv_draw_label_dsc_init(&glyph);
    glyph.text = LV_SYMBOL_RIGHT;
    glyph.font = lv_font_get_default();
    glyph.color = C_ACCENT;
    glyph.align = LV_TEXT_ALIGN_RIGHT;
    area.y1 += (lv_area_get_height(&area) - lv_font_get_line_height(glyph.font)) / 2;
    lv_draw_label(lv_event_get_layer(event), &glyph, &area);
}

static void build_category_menu(lv_obj_t *parent)
{
    lv_obj_t *row = NULL;
    for (size_t i = 0; i < sizeof(s_settings_pages) / sizeof(s_settings_pages[0]); ++i) {
        if (i % 2 == 0) {
            row = lv_obj_create(parent);
            lv_obj_remove_style_all(row);
            lv_obj_set_size(row, LV_PCT(100), SETTINGS_CATEGORY_HEIGHT);
            lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
            lv_obj_set_style_pad_column(row, SETTINGS_ROW_GAP, 0);
            lv_obj_set_scrollable(row, false);
        }
        lv_obj_t *card = lv_button_create(row);
        lv_obj_remove_style_all(card);
        settings_style_card(card);
        lv_obj_set_flex_grow(card, 1);
        lv_obj_set_height(card, LV_PCT(100));
        lv_obj_set_style_pad_hor(card, SETTINGS_ROW_PAD, 0);
        lv_obj_add_style(card, &s_styles->pressed, LV_STATE_PRESSED);
        lv_obj_add_style(card, &s_styles->pressed, LV_STATE_FOCUSED);
        lv_obj_add_event_cb(card, settings_open_page_cb, LV_EVENT_CLICKED, (void *)&s_settings_pages[i]);

        lv_obj_t *title = lv_label_create(card);
        lv_label_set_text(title, L(s_settings_pages[i].title));
        lv_obj_set_style_text_color(title, C_INK, 0);
        lv_obj_set_width(title, LV_PCT(88));
        lv_obj_align(title, LV_ALIGN_LEFT_MID, 0, 0);
        lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);

        lv_obj_add_event_cb(card, settings_draw_category_arrow, LV_EVENT_DRAW_MAIN, NULL);
    }
}

static void settings_create_layout(void)
{
    lv_display_t *display = lv_obj_get_display(s_settings_parent);
    const int32_t width = lv_display_get_horizontal_resolution(display);
    const int32_t height = lv_display_get_vertical_resolution(display);
    desktop_fullscreen_layout_style_panel(s_settings_parent, C_CANVAS, 0);
    lv_obj_set_size(s_settings_parent, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_pad_hor(s_settings_parent, width * 2 / 100, 0);
    lv_obj_set_style_pad_top(s_settings_parent, height * 3 / 100, 0);
    lv_obj_set_style_pad_bottom(s_settings_parent, height * 2 / 100, 0);
    lv_obj_set_style_pad_row(s_settings_parent, 8, 0);
    lv_obj_set_flex_flow(s_settings_parent, LV_FLEX_FLOW_COLUMN);

    s_header = lv_obj_create(s_settings_parent);
    desktop_fullscreen_layout_style_panel(s_header, C_CANVAS, 0);
    lv_obj_set_size(s_header, LV_PCT(100), SETTINGS_HEADER_HEIGHT);
    s_page_title = lv_label_create(s_header);
    lv_obj_set_width(s_page_title, LV_PCT(64));
    lv_label_set_long_mode(s_page_title, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(s_page_title, C_INK, 0);
    lv_obj_align(s_page_title, LV_ALIGN_LEFT_MID, 0, 0);

    s_content = lv_obj_create(s_settings_parent);
    desktop_fullscreen_layout_style_panel(s_content, C_CANVAS, 0);
    lv_obj_set_width(s_content, LV_PCT(100));
    lv_obj_set_flex_grow(s_content, 1);
    lv_obj_set_scrollable(s_content, true);
    lv_obj_set_scroll_dir(s_content, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_content, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_bg_color(s_content, C_DIVIDER, LV_PART_SCROLLBAR);
}

static lv_obj_t *settings_page_column(void)
{
    lv_obj_t *column = desktop_fullscreen_layout_create_panel(s_content, C_CANVAS, 100, 0,
                                                            LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_max_width(column, SETTINGS_PAGE_MAX_WIDTH, 0);
    lv_obj_set_height(column, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_row(column, SETTINGS_ROW_GAP, 0);
    lv_obj_align(column, LV_ALIGN_TOP_MID, 0, 0);
    return column;
}

static void settings_show_page(const settings_page_t *page)
{
    /* The fullscreen view repaints once after all mutations, including overlay removal. */
    lv_display_t *display = lv_obj_get_display(s_settings_parent);
    lv_display_enable_invalidation(display, false);
    settings_clear_page_widgets();
    if (s_page_column != NULL) {
        lv_obj_set_hidden(s_page_column, page == NULL);
        if (lv_obj_get_child_count(s_page_column) > 0) lv_obj_clean(s_page_column);
    }
    if (s_category_menu != NULL) {
        lv_obj_set_hidden(s_category_menu, page != NULL);
    }
    lv_label_set_text(s_page_title, L(page != NULL ? page->title : DESKTOP_TEXT_APP_SETTINGS));
    if (page != NULL && s_back_button == NULL) {
        s_back_button = settings_button(s_header, L(DESKTOP_TEXT_SETTINGS_BACK), false);
        lv_obj_set_size(s_back_button, SETTINGS_BACK_BUTTON_WIDTH, SETTINGS_BUTTON_HEIGHT);
        lv_obj_align(s_back_button, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_add_event_cb(s_back_button, settings_open_page_cb, LV_EVENT_CLICKED, NULL);
    }
    if (s_back_button != NULL) {
        lv_obj_set_hidden(s_back_button, page == NULL);
    }
    if (page != NULL) {
        if (s_page_column == NULL) s_page_column = settings_page_column();
        page->build(s_page_column);
    } else if (s_category_menu == NULL) {
        s_category_menu = settings_page_column();
        build_category_menu(s_category_menu);
    }
    lv_obj_scroll_to_y(s_content, 0, LV_ANIM_OFF);
    lv_display_enable_invalidation(display, true);
    lv_obj_invalidate(s_settings_parent);
}

bool app_settings_view_prepare_close(void)
{
    return media_catalog_cancel(settings_standby_catalog_ready);
}

void app_settings_view_destroy(void)
{
    settings_clear_page_widgets();
    s_toast_cb = NULL;
    s_language_cb = NULL;
    s_font_cb = NULL;
    s_theme_cb = NULL;
    if (s_pending_page != NULL) {
        lv_display_remove_event_cb_with_user_data(lv_obj_get_display(s_settings_parent),
                                                  settings_page_presented, NULL);
    }
    s_pending_page = NULL;
    s_settings_parent = NULL;
    s_back_button = NULL;
    s_page_column = NULL;
    s_category_menu = NULL;
    s_page_title = NULL;
    s_content = NULL;
    s_header = NULL;
}

void app_settings_view_build(lv_obj_t *parent,
                             app_settings_view_toast_cb_t toast_cb,
                             app_settings_view_language_cb_t language_cb,
                             app_settings_view_font_cb_t font_cb,
                             app_settings_view_theme_cb_t theme_cb)
{
    app_settings_view_destroy();
    if (parent == NULL) {
        return;
    }
    s_toast_cb = toast_cb;
    s_language_cb = language_cb;
    s_font_cb = font_cb;
    s_theme_cb = theme_cb;
    s_settings_parent = parent;

    const bool resume_appearance = s_theme_resume_pending;
    s_theme_resume_pending = false;
    lv_obj_clean(parent);
    settings_init_styles();
    settings_create_layout();
    settings_show_page(resume_appearance ? &s_settings_pages[0] : NULL);
}
