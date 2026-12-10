#include "app_serial_ui.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "lvgl.h"
#include "desktop_language.h"
#include "desktop_fullscreen_layout.h"
#include "desktop_theme.h"
#include "sdkconfig.h"
#include "serial_terminal.h"

#define L(key) desktop_language_lookup(key)

#define C_SURFACE     DESKTOP_THEME_COLOR(0xF7FAFD, MONITOR_PANEL)
#define C_MUTED       DESKTOP_THEME_COLOR(0xE2ECF6, MONITOR_CONTROL)
#define C_INK         DESKTOP_THEME_COLOR(0x122033, MONITOR_TEXT)
#define C_SYSTEM      DESKTOP_THEME_COLOR(0x101A2B, MONITOR_PANEL)
#define C_SYSTEM_TEXT DESKTOP_THEME_COLOR(0xF8FBFF, MONITOR_TEXT)
#define C_ACCENT      DESKTOP_THEME_COLOR(0x147EFB, MONITOR_CYAN)
#define C_ACCENT_SOFT DESKTOP_THEME_COLOR(0xD9EAFF, MONITOR_CONTROL_ACTIVE)
#define C_DIVIDER     DESKTOP_THEME_COLOR(0xD9E0E7, MONITOR_BORDER)

#define C_SERIAL_RX  lv_color_hex(0x4CC9F0)
#define C_SERIAL_TX  lv_color_hex(0xF4A261)

#define SERIAL_INPUT_HEIGHT 96

typedef enum {
    SERIAL_COMMAND_STATUS,
    SERIAL_COMMAND_TOUCH,
    SERIAL_COMMAND_NETWORK,
    SERIAL_COMMAND_SEND,
    SERIAL_COMMAND_CLEAR,
} serial_command_id_t;

static lv_obj_t *s_terminal;
static lv_obj_t *s_log;
static lv_obj_t *s_input;
static lv_obj_t *s_keyboard;
static lv_obj_t *s_pin_page;
static lv_obj_t *s_tx_dropdown;
static lv_obj_t *s_rx_dropdown;
static lv_timer_t *s_refresh_timer;
static unsigned int s_history_revision;

/** @brief Page-owned PSRAM history buffer, accessed only by the LVGL task. */
static char *s_history_text;
static app_serial_toast_cb_t s_show_toast;

static void style_surface(lv_obj_t *obj, lv_color_t bg, int radius)
{
    lv_obj_remove_style_all(obj);
    lv_obj_set_style_bg_color(obj, bg, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_grad_dir(obj, LV_GRAD_DIR_NONE, 0);
    lv_obj_set_style_radius(obj, radius, 0);
    lv_obj_set_style_border_width(obj, 1, 0);
    lv_obj_set_style_border_color(obj, C_DIVIDER, 0);
    lv_obj_set_style_border_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
}

static lv_obj_t *make_button(lv_obj_t *parent, const char *text, int x, int y, int w, int h,
                             lv_color_t bg, lv_event_cb_t callback, void *user_data)
{
    lv_obj_t *button = lv_button_create(parent);
    style_surface(button, bg, 12);
    lv_obj_set_pos(button, x, y);
    lv_obj_set_size(button, w, h);
    lv_obj_set_style_bg_color(button, C_ACCENT_SOFT, LV_STATE_PRESSED);
    lv_obj_set_style_border_color(button, C_ACCENT, LV_STATE_FOCUSED);
    lv_obj_set_style_border_width(button, 2, LV_STATE_FOCUSED);
    lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, user_data);
    lv_obj_t *label = lv_label_create(button);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, C_INK, 0);
    lv_obj_center(label);
    return button;
}

static void serial_update_row(uint32_t index, const char *text)
{
    lv_obj_t *label = lv_obj_get_child(s_log, index);
    if (label == NULL) {
        label = lv_label_create(s_log);
        lv_obj_set_width(label, LV_PCT(100));
        lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
    }
    if (strcmp(lv_label_get_text(label), text) != 0) {
        lv_label_set_text(label, text);
    }
    lv_color_t color = C_SYSTEM_TEXT;
    if (strncmp(text, "[RX] ", 5) == 0) {
        color = C_SERIAL_RX;
    } else if (strncmp(text, "[TX] ", 5) == 0) {
        color = C_SERIAL_TX;
    }
    if (!lv_color_eq(lv_obj_get_style_text_color(label, LV_PART_MAIN), color)) {
        lv_obj_set_style_text_color(label, color, 0);
    }
}

/* Reuse the rows that rolled out of the terminal's history for new messages. */
static void serial_reuse_rows(const char *first_line, unsigned int changes)
{
    const uint32_t count = lv_obj_get_child_count(s_log);
    uint32_t skip = 0;
    /* A full single-line history evicts one row per new message. Use that
     * position first, as adjacent messages can have identical text. */
    if (count == SERIAL_TERMINAL_HISTORY_LIMIT && changes < count &&
        strcmp(lv_label_get_text(lv_obj_get_child(s_log, changes)), first_line) == 0) {
        skip = changes;
    } else {
        while (skip < count &&
               strcmp(lv_label_get_text(lv_obj_get_child(s_log, skip)), first_line) != 0) {
            ++skip;
        }
    }
    if (skip < count) {
        for (uint32_t i = 0; i < skip; ++i) {
            lv_obj_move_to_index(lv_obj_get_child(s_log, 0), -1);
        }
    }
}

static void serial_history_refresh(lv_timer_t *timer)
{
    (void)timer;
    if (s_terminal == NULL || s_pin_page != NULL) {
        return;
    }
    unsigned int revision = serial_terminal_history_revision();
    if (revision == s_history_revision) {
        return;
    }
    const unsigned int changes = revision - s_history_revision;
    s_history_revision = revision;
    uint32_t rows = 0;
    if (s_history_text == NULL ||
        serial_terminal_history_format(s_history_text, SERIAL_TERMINAL_HISTORY_TEXT_SIZE) == 0) {
        serial_update_row(rows++, L(DESKTOP_TEXT_SERIAL_EMPTY));
    } else {
        char *line = s_history_text;
        while (*line != '\0') {
            char *line_end = strchr(line, '\n');
            if (line_end != NULL) {
                *line_end = '\0';
            }
            if (rows == 0) {
                serial_reuse_rows(line, changes);
            }
            serial_update_row(rows++, line);
            if (line_end == NULL) {
                break;
            }
            line = line_end + 1;
        }
    }
    while (lv_obj_get_child_count(s_log) > rows) {
        lv_obj_delete(lv_obj_get_child(s_log, -1));
    }
    lv_obj_scroll_to_y(s_terminal, LV_COORD_MAX, LV_ANIM_OFF);
}

static void serial_keyboard_show(void)
{
    lv_keyboard_set_textarea(s_keyboard, s_input);
    lv_obj_remove_flag(s_keyboard, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_keyboard);
}

static void serial_input_focus_cb(lv_event_t *event)
{
    (void)event;
    serial_keyboard_show();
}

/**
 * @brief Ignore empty input and send the entered command to the terminal service.
 */
static void serial_send_input(void)
{
    const char *text = lv_textarea_get_text(s_input);

    if (text == NULL || text[0] == '\0') {
        s_show_toast(L(DESKTOP_TEXT_SERIAL_INPUT_REQUIRED));
        return;
    }
    esp_err_t err = serial_terminal_send(text);
    if (err != ESP_OK) {
        s_show_toast(L(DESKTOP_TEXT_SERIAL_UNAVAILABLE));
        return;
    }
    lv_textarea_set_text(s_input, "");
    serial_history_refresh(NULL);
    s_show_toast(L(DESKTOP_TEXT_SERIAL_SENT));
}

/**
 * @brief Hide the keyboard for taps outside the keyboard and command field.
 * @param event LVGL background event.
 */
static void serial_background_cb(lv_event_t *event)
{
    lv_obj_t *target = lv_event_get_target_obj(event);
    if (s_keyboard == NULL || target == s_keyboard) {
        return;
    }
    if (target == s_input) {
        serial_keyboard_show();
        return;
    }
    lv_obj_add_flag(s_keyboard, LV_OBJ_FLAG_HIDDEN);
    lv_keyboard_set_textarea(s_keyboard, NULL);
}

static void serial_keyboard_cb(lv_event_t *event)
{
    switch (lv_event_get_code(event)) {
        case LV_EVENT_READY:
            serial_send_input();
            break;
        case LV_EVENT_CANCEL:
            lv_obj_add_flag(s_keyboard, LV_OBJ_FLAG_HIDDEN);
            lv_keyboard_set_textarea(s_keyboard, NULL);
            break;
        default:
            break;
    }
}

static void serial_command_cb(lv_event_t *event)
{
    serial_command_id_t command_id =
        (serial_command_id_t)(uintptr_t)lv_event_get_user_data(event);
    switch (command_id) {
        case SERIAL_COMMAND_STATUS:
            if (serial_terminal_send("status") != ESP_OK) {
                s_show_toast(L(DESKTOP_TEXT_SERIAL_UNAVAILABLE));
                return;
            }
            break;
        case SERIAL_COMMAND_TOUCH:
            if (serial_terminal_send("touch") != ESP_OK) {
                s_show_toast(L(DESKTOP_TEXT_SERIAL_UNAVAILABLE));
                return;
            }
            break;
        case SERIAL_COMMAND_NETWORK:
            if (serial_terminal_send("network") != ESP_OK) {
                s_show_toast(L(DESKTOP_TEXT_SERIAL_UNAVAILABLE));
                return;
            }
            break;
        case SERIAL_COMMAND_SEND:
            serial_send_input();
            return;
        case SERIAL_COMMAND_CLEAR:
            serial_terminal_history_clear();
            serial_history_refresh(NULL);
            return;
    }
    serial_history_refresh(NULL);
    s_show_toast(L(DESKTOP_TEXT_SERIAL_SENT));
}

static void pin_page_close(lv_event_t *event)
{
    (void)event;
    lv_obj_delete(s_pin_page);
    s_pin_page = NULL;
    s_tx_dropdown = NULL;
    s_rx_dropdown = NULL;
    lv_obj_remove_flag(lv_obj_get_parent(s_terminal), LV_OBJ_FLAG_HIDDEN);
    serial_history_refresh(NULL);
}

static int selected_pin(lv_obj_t *dropdown)
{
    char value[8];
    lv_dropdown_get_selected_str(dropdown, value, sizeof(value));
    return atoi(value);
}

static void pin_page_save(lv_event_t *event)
{
    esp_err_t err = serial_terminal_set_pins(selected_pin(s_tx_dropdown), selected_pin(s_rx_dropdown));
    if (err != ESP_OK) {
        s_show_toast(L(err == ESP_ERR_INVALID_ARG ? DESKTOP_TEXT_SERIAL_PINS_INVALID : DESKTOP_TEXT_SETTINGS_APPLY_FAILED));
        return;
    }
    pin_page_close(event);
}

static lv_obj_t *pin_dropdown(const char *title, serial_terminal_direction_t direction, int current)
{
    lv_obj_t *row = desktop_fullscreen_layout_create_panel(s_pin_page, C_SURFACE, 100, 0, LV_FLEX_FLOW_ROW);
    lv_obj_set_height(row, LV_SIZE_CONTENT);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 16, 0);
    lv_obj_t *label = lv_label_create(row);
    lv_label_set_text(label, title);
    lv_obj_set_style_text_color(label, C_INK, 0);

    char options[(GPIO_NUM_MAX + 1) * 5];
    size_t length = 0;
    unsigned selected = 0;
    unsigned count = 0;
    for (int pin = -1; pin < GPIO_NUM_MAX; ++pin) {
        if (pin != current && !serial_terminal_pin_available(direction, pin)) {
            continue;
        }
        if (pin == current) {
            selected = count;
        }
        length += snprintf(options + length, sizeof(options) - length, "%s%d", count ? "\n" : "", pin);
        ++count;
    }
    lv_obj_t *dropdown = lv_dropdown_create(row);
    lv_dropdown_set_options(dropdown, options);
    lv_dropdown_set_selected(dropdown, selected);
    lv_obj_set_width(dropdown, LV_PCT(45));
    return dropdown;
}

static void pin_page_open(lv_event_t *event)
{
    (void)event;
    int tx;
    int rx;
    if (!serial_terminal_get_pins(&tx, &rx)) {
        s_show_toast(L(DESKTOP_TEXT_SERIAL_UNAVAILABLE));
        return;
    }
    lv_obj_add_flag(s_keyboard, LV_OBJ_FLAG_HIDDEN);
    lv_keyboard_set_textarea(s_keyboard, NULL);
    lv_obj_t *content = lv_obj_get_parent(s_terminal);
    lv_obj_add_flag(content, LV_OBJ_FLAG_HIDDEN);
    s_pin_page = desktop_fullscreen_layout_create_panel(lv_obj_get_parent(content), C_SURFACE, 100, 12,
                                                       LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(s_pin_page, 16, 0);
    lv_obj_set_style_pad_row(s_pin_page, 12, 0);
    lv_obj_t *title = lv_label_create(s_pin_page);
    lv_label_set_text(title, L(DESKTOP_TEXT_SERIAL_PINS));
    lv_obj_set_style_text_color(title, C_INK, 0);
    s_rx_dropdown = pin_dropdown("RX GPIO", SERIAL_TERMINAL_DIRECTION_RX, rx);
    s_tx_dropdown = pin_dropdown("TX GPIO", SERIAL_TERMINAL_DIRECTION_TX, tx);
    make_button(s_pin_page, L(DESKTOP_TEXT_SETTINGS_BATTERY_SAVE), 0, 0, 180, 46,
                C_ACCENT_SOFT, pin_page_save, NULL);
    make_button(s_pin_page, L(DESKTOP_TEXT_ALBUM_CANCEL), 0, 0, 180, 46,
                C_MUTED, pin_page_close, NULL);
}

/**
 * @brief Release the refresh timer, keyboard and history buffer.
 */
void app_serial_ui_destroy(void)
{
    if (s_refresh_timer != NULL) {
        lv_timer_delete(s_refresh_timer);
        s_refresh_timer = NULL;
    }
    if (s_keyboard != NULL) {
        lv_obj_delete(s_keyboard);
        s_keyboard = NULL;
    }
    s_pin_page = NULL;
    s_tx_dropdown = NULL;
    s_rx_dropdown = NULL;
    s_terminal = NULL;
    s_log = NULL;
    s_input = NULL;
    s_show_toast = NULL;
    heap_caps_free(s_history_text);
    s_history_text = NULL;
}

void app_serial_ui_build(lv_obj_t *body, lv_obj_t *screen, app_serial_toast_cb_t show_toast)
{
    if (s_history_text == NULL) {
        s_history_text = heap_caps_malloc(SERIAL_TERMINAL_HISTORY_TEXT_SIZE, MALLOC_CAP_SPIRAM);
        if (s_history_text == NULL) {
            ESP_LOGW("SerialUI", "terminal history buffer unavailable");
        }
    }
    s_show_toast = show_toast;
    const lv_color_t canvas = DESKTOP_THEME_COLOR(0xDCE8F5, MONITOR_SCREEN);
    desktop_fullscreen_layout_t layout;
    if (!desktop_fullscreen_layout_create(body, canvas, NULL, &layout)) {
        return;
    }

    s_terminal = desktop_fullscreen_layout_create_panel(
        layout.content, C_SYSTEM, 69, 16, LV_FLEX_FLOW_COLUMN);
    lv_obj_add_flag(s_terminal, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(s_terminal, LV_DIR_VER);
    lv_obj_set_style_pad_all(s_terminal, 16, 0);
    s_log = lv_obj_create(s_terminal);
    lv_obj_remove_style_all(s_log);
    lv_obj_set_width(s_log, LV_PCT(100));
    lv_obj_set_height(s_log, LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(s_log, 24, 0);
    lv_obj_set_flex_flow(s_log, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_log, 4, 0);
    lv_obj_set_style_pad_bottom(s_log, 4, 0);
    lv_obj_clear_flag(s_log, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *controls = desktop_fullscreen_layout_create_panel(
        layout.content, canvas, 30, 0, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(controls, 10, 0);
    lv_obj_add_flag(controls, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(controls, LV_DIR_VER);
    s_input = lv_textarea_create(controls);
    style_surface(s_input, C_SURFACE, 10);
    if (DESKTOP_THEME_TECH) {
        lv_obj_set_style_text_color(s_input, C_INK, 0);
        lv_obj_set_style_text_color(s_input, lv_color_hex(MONITOR_MUTED), LV_PART_TEXTAREA_PLACEHOLDER);
        lv_obj_set_style_border_color(s_input, C_ACCENT, LV_STATE_FOCUSED);
    }
    lv_obj_set_width(s_input, LV_PCT(100));
    lv_textarea_set_one_line(s_input, true);
    lv_obj_set_height(s_input, SERIAL_INPUT_HEIGHT);
    {
        const lv_font_t *font = lv_obj_get_style_text_font(s_input, LV_PART_MAIN);
        const int32_t line_height = font != NULL ? lv_font_get_line_height(font) : 0;
        lv_obj_set_style_pad_top(s_input, (SERIAL_INPUT_HEIGHT - line_height) / 2, 0);
    }
    lv_obj_set_style_pad_left(s_input, 12, 0);
#if CONFIG_FACTORY_UART_ENABLE
    lv_textarea_set_max_length(s_input, CONFIG_FACTORY_UART_MESSAGE_MAX_LENGTH);
#else
    lv_textarea_set_max_length(s_input, 128);
#endif
    lv_textarea_set_placeholder_text(s_input, L(DESKTOP_TEXT_SERIAL_INPUT_HINT));
    lv_obj_add_event_cb(s_input, serial_input_focus_cb, LV_EVENT_FOCUSED, NULL);
    lv_obj_add_event_cb(screen, serial_background_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *send = make_button(controls, L(DESKTOP_TEXT_SERIAL_SEND), 0, 0, 1, 54,
                                 C_ACCENT_SOFT, serial_command_cb,
                                 (void *)(uintptr_t)SERIAL_COMMAND_SEND);
    lv_obj_set_width(send, LV_PCT(100));
    int tx;
    int rx;
    if (serial_terminal_get_pins(&tx, &rx)) {
        lv_obj_t *pins = make_button(controls, L(DESKTOP_TEXT_SERIAL_PINS), 0, 0, 1, 48,
                                     C_MUTED, pin_page_open, NULL);
        lv_obj_set_width(pins, LV_PCT(100));
    }
    lv_obj_t *status = make_button(controls, L(DESKTOP_TEXT_APP_STATUS), 0, 0, 1, 48,
                                   C_MUTED, serial_command_cb,
                                   (void *)(uintptr_t)SERIAL_COMMAND_STATUS);
    lv_obj_set_width(status, LV_PCT(100));
    lv_obj_t *touch = make_button(controls, L(DESKTOP_TEXT_SERIAL_TOUCH_BUTTON), 0, 0, 1, 48,
                                  C_MUTED, serial_command_cb,
                                  (void *)(uintptr_t)SERIAL_COMMAND_TOUCH);
    lv_obj_set_width(touch, LV_PCT(100));
    lv_obj_t *network = make_button(controls, L(DESKTOP_TEXT_SERIAL_NETWORK_BUTTON), 0, 0, 1, 48,
                                    C_MUTED, serial_command_cb,
                                    (void *)(uintptr_t)SERIAL_COMMAND_NETWORK);
    lv_obj_set_width(network, LV_PCT(100));
    lv_obj_t *clear = make_button(controls, L(DESKTOP_TEXT_SERIAL_CLEAR), 0, 0, 1, 48,
                                  C_ACCENT_SOFT, serial_command_cb,
                                  (void *)(uintptr_t)SERIAL_COMMAND_CLEAR);
    lv_obj_set_width(clear, LV_PCT(100));

    s_keyboard = lv_keyboard_create(screen);
    desktop_theme_style_keyboard(s_keyboard);
    lv_obj_set_size(s_keyboard, LV_PCT(92), LV_PCT(40));
    lv_obj_align(s_keyboard, LV_ALIGN_BOTTOM_MID, 0, -24);
    lv_keyboard_set_textarea(s_keyboard, s_input);
    lv_obj_add_event_cb(s_keyboard, serial_keyboard_cb, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(s_keyboard, serial_keyboard_cb, LV_EVENT_CANCEL, NULL);
    lv_obj_add_flag(s_keyboard, LV_OBJ_FLAG_HIDDEN);
    s_history_revision = UINT_MAX;
    serial_history_refresh(NULL);
    s_refresh_timer = lv_timer_create(serial_history_refresh, 200, NULL);
}
