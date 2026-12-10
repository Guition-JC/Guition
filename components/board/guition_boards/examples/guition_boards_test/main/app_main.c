#include "sdkconfig.h"
#if CONFIG_ESP_BOARD_DEV_BUTTON_SUPPORT && CONFIG_ESP_BOARD_DEV_BUTTON_SUB_GPIO_SUPPORT && CONFIG_ESP_BOARD_PERIPH_GPIO_SUPPORT
#define TEST_HAS_GPIO_BOOT 1
#include "dev_button.h"
#include "periph_gpio.h"
#else
#define TEST_HAS_GPIO_BOOT 0
#endif
#include "esp_board_manager.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "test_accessories.h"
#include "test_audio.h"
#include "test_display.h"
#include "test_model.h"
#include "test_storage.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#ifdef CONFIG_GUITION_TEST_LANGUAGE_CHINESE
#include "test_font.h"
#define T(en, zh) zh
#else
#define T(en, zh) en
#endif

typedef enum { SCREEN, TOUCH, RECORD, SPEAKER, SD, BOOT, STRIP, KNOB, ITEM_COUNT } item_t;
typedef struct {
    esp_err_t err;
    bool cancelled;
    char detail[240];
    char names[TEST_DIRECTORY_LIMIT][TEST_NAME_SIZE];
    size_t count;
} result_t;
static const char *titles[] = {T("Screen colors", "屏幕颜色"),   T("Touch test", "触摸测试"),
                               T("Record / replay", "录音回放"), T("Speaker test", "喇叭测试"),
                               T("SD card", "SD卡测试"),         T("BOOT button", "BOOT按键"),
                               T("HSV light strip", "HSV灯带"), T("Knob test", "旋钮测试")};
static bool supported[ITEM_COUNT], automatic, busy, worker_active;
static item_t current;
static atomic_bool cancelled;
static QueueHandle_t jobs, results;
static int auto_next;
static int64_t started, next_auto;
static int color_index;
#if TEST_HAS_GPIO_BOOT
static int boot_initial, boot_candidate;
static int boot_level;
static int64_t boot_candidate_since;
static periph_gpio_handle_t *boot_gpio;
static lv_obj_t *boot_lamp;
#endif
static lv_obj_t *menu, *page, *status, *info, *touch_area, *stop_button;
static test_point_history_t history;
static bool drawing;
static bool strip_active, knob_active;
static lv_obj_t *hsv_sliders[3], *hsv_labels[3], *knob_dial;
static int hsv_values[3] = {0, 100, 20};
static int knob_count, knob_direction;
static result_t result;
static const uint32_t colors[] = {0xff0000, 0x00ff00, 0x0000ff, 0xffffff, 0x000000};

static void ui_menu(void);
static void start_test(item_t item);
static void draw_history(lv_event_t *event);
static void finish(esp_err_t err, bool was_cancelled);
static esp_err_t close_accessories(void)
{
    esp_err_t err = ESP_OK;
    if (strip_active) {
        err = test_strip_stop();
        if (err == ESP_OK)
            strip_active = false;
    }
    if (knob_active) {
        esp_err_t knob_err = test_knob_stop();
        if (knob_err == ESP_OK)
            knob_active = false;
        if (err == ESP_OK)
            err = knob_err;
    }
    return err;
}
static void reset_screen(void)
{
    lv_obj_clean(lv_screen_active());
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(0x101820), 0);
    page = menu = status = info = touch_area = stop_button = knob_dial = NULL;
    memset(hsv_sliders, 0, sizeof(hsv_sliders));
    memset(hsv_labels, 0, sizeof(hsv_labels));
#if TEST_HAS_GPIO_BOOT
    boot_lamp = NULL;
#endif
}
static lv_obj_t *label(lv_obj_t *parent, const char *text)
{
    lv_obj_t *obj = lv_label_create(parent);
    lv_label_set_text(obj, text);
    lv_obj_set_width(obj, lv_pct(100));
    lv_label_set_long_mode(obj, LV_LABEL_LONG_WRAP);
    return obj;
}
static void back_event(lv_event_t *event)
{
    (void)event;
    esp_err_t err = close_accessories();
    if (err != ESP_OK) {
        snprintf(result.detail, sizeof(result.detail), "Stop: %s", esp_err_to_name(err));
        finish(err, false);
        return;
    }
    if (busy) {
        atomic_store(&cancelled, true);
        if (worker_active) {
            lv_obj_add_state(stop_button, LV_STATE_DISABLED);
            return;
        }
        busy = false;
        drawing = false;
        snprintf(result.detail, sizeof(result.detail), "%s", T("Cancelled", "已取消"));
    }
    ui_menu();
}
static void clear_event(lv_event_t *event)
{
    (void)event;
    memset(&history, 0, sizeof(history));
    if (touch_area)
        lv_obj_invalidate(touch_area);
}
static lv_obj_t *button(lv_obj_t *parent, const char *text, lv_event_cb_t cb, void *data)
{
    lv_obj_t *obj = lv_button_create(parent);
    lv_obj_set_size(obj, lv_pct(100), 44);
    lv_obj_add_event_cb(obj, cb, LV_EVENT_CLICKED, data);
    lv_obj_t *caption = lv_label_create(obj);
    lv_label_set_text(caption, text);
    lv_obj_center(caption);
    return obj;
}
static void select_event(lv_event_t *event) { start_test((item_t)(uintptr_t)lv_event_get_user_data(event)); }
static void make_page(const char *title)
{
    reset_screen();
    page = lv_obj_create(lv_screen_active());
    lv_obj_set_size(page, lv_pct(100), lv_pct(100));
    lv_obj_set_style_pad_all(page, 8, 0);
    lv_obj_set_style_pad_row(page, 4, 0);
    lv_obj_set_flex_flow(page, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_bg_color(page, lv_color_hex(0x101820), 0);
    lv_obj_set_style_text_color(page, lv_color_white(), 0);
    label(page, title);
    status = label(page, T("Running", "正在测试"));
    info = label(page, "");
}
static void accessory_finish(esp_err_t err, const char *detail)
{
    snprintf(result.detail, sizeof(result.detail), "%s", detail);
    if (automatic || err != ESP_OK) {
        esp_err_t stop_err = close_accessories();
        if (stop_err != ESP_OK) {
            err = stop_err;
            snprintf(result.detail, sizeof(result.detail), "Stop: %s", esp_err_to_name(stop_err));
        }
    }
    finish(err, false);
}
static void update_hsv_colors(void)
{
    lv_color_t color = lv_color_hsv_to_rgb(hsv_values[0], hsv_values[1], hsv_values[2]);
    for (unsigned i = 0; i < 3; i++) {
        if (!hsv_sliders[i])
            continue;
        lv_obj_set_style_bg_color(hsv_sliders[i], color, LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(hsv_sliders[i], color, LV_PART_KNOB);
        lv_obj_set_style_bg_color(hsv_sliders[i], lv_color_mix(color, lv_color_hex(0x808080), LV_OPA_40),
                                 LV_PART_MAIN);
        lv_obj_set_style_outline_color(hsv_sliders[i], lv_color_white(), LV_PART_KNOB);
        lv_obj_set_style_outline_width(hsv_sliders[i], 2, LV_PART_KNOB);
        lv_obj_set_style_outline_pad(hsv_sliders[i], 0, LV_PART_KNOB);
    }
}
static void apply_hsv(void)
{
    update_hsv_colors();
    esp_err_t err = test_strip_set_hsv(hsv_values[0], (hsv_values[1] * 255 + 50) / 100,
                                     (hsv_values[2] * 255 + 50) / 100);
    if (err != ESP_OK) {
        char detail[64];
        snprintf(detail, sizeof(detail), "HSV: %s", esp_err_to_name(err));
        accessory_finish(err, detail);
    } else {
        lv_label_set_text_fmt(info, "H:%d  S:%d%%  V:%d%%", hsv_values[0], hsv_values[1], hsv_values[2]);
    }
}
static void hsv_event(lv_event_t *event)
{
    if (!strip_active)
        return;
    unsigned index = (uintptr_t)lv_event_get_user_data(event);
    hsv_values[index] = lv_slider_get_value(hsv_sliders[index]);
    lv_label_set_text_fmt(hsv_labels[index], "%c: %d", "HSV"[index], hsv_values[index]);
    apply_hsv();
}
static void make_hsv_controls(void)
{
    for (unsigned i = 0; i < 3; i++) {
        lv_obj_t *row = lv_obj_create(page);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, lv_pct(100), 32);
        lv_obj_set_scrollable(row, false);
        lv_obj_move_to_index(row, 3 + i);
        hsv_labels[i] = lv_label_create(row);
        lv_label_set_text_fmt(hsv_labels[i], "%c: %d", "HSV"[i], hsv_values[i]);
        lv_obj_align(hsv_labels[i], LV_ALIGN_LEFT_MID, 0, 0);
        hsv_sliders[i] = lv_slider_create(row);
        lv_obj_set_size(hsv_sliders[i], lv_pct(60), 8);
        lv_obj_align(hsv_sliders[i], LV_ALIGN_RIGHT_MID, -8, 0);
        lv_slider_set_range(hsv_sliders[i], 0, i ? 100 : 359);
        lv_slider_set_value(hsv_sliders[i], hsv_values[i], LV_ANIM_OFF);
        lv_obj_add_event_cb(hsv_sliders[i], hsv_event, LV_EVENT_VALUE_CHANGED, (void *)(uintptr_t)i);
    }
}
static void update_knob_dial(int count)
{
    /* One displayed revolution is 24 encoder steps; reduce before multiplying. */
    int step = count % 24;
    if (step < 0)
        step += 24;
    lv_arc_set_value(knob_dial, step * 15);
}
static void make_knob_dial(void)
{
    int diameter = LV_MIN(test_display_width() * 3 / 5, test_display_height() - 180);
    diameter = LV_MAX(diameter, 48);
    lv_obj_t *row = lv_obj_create(page);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, lv_pct(100), diameter + 12);
    lv_obj_set_scrollable(row, false);
    lv_obj_move_to_index(row, 2);
    knob_dial = lv_arc_create(row);
    lv_obj_set_size(knob_dial, diameter, diameter);
    lv_obj_center(knob_dial);
    lv_arc_set_rotation(knob_dial, 270);
    lv_arc_set_bg_angles(knob_dial, 0, 360);
    lv_arc_set_range(knob_dial, 0, 360);
    lv_obj_set_style_pad_all(knob_dial, 0, LV_PART_MAIN);
    lv_obj_set_style_arc_width(knob_dial, 8, LV_PART_MAIN);
    lv_obj_set_style_arc_width(knob_dial, 8, LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(knob_dial, LV_OPA_TRANSP, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(knob_dial, lv_color_hex(0x465460), LV_PART_MAIN);
    lv_obj_set_style_arc_color(knob_dial, lv_color_hex(0x30e060), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(knob_dial, lv_color_hex(0x30e060), LV_PART_KNOB);
    lv_obj_set_style_outline_width(knob_dial, 2, LV_PART_KNOB);
    lv_obj_set_style_outline_color(knob_dial, lv_color_white(), LV_PART_KNOB);
    lv_obj_set_clickable(knob_dial, false);
    lv_obj_set_scrollable(knob_dial, false);
    lv_obj_set_click_focusable(knob_dial, false);
    lv_obj_set_style_text_align(info, LV_TEXT_ALIGN_CENTER, 0);
    update_knob_dial(0);
}
static lv_obj_t *touch_hold_button(const char *text, lv_event_cb_t callback, lv_align_t align)
{
    lv_obj_t *obj = button(touch_area, text, callback, NULL);
    lv_obj_remove_event_cb(obj, callback);
    lv_obj_add_event_cb(obj, callback, LV_EVENT_LONG_PRESSED, NULL);
    lv_obj_set_size(obj, lv_pct(48), 36);
    lv_obj_align(obj, align, 0, -4);
    lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    return obj;
}
static void make_touch_page(void)
{
    reset_screen();
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_black(), 0);
    touch_area = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(touch_area);
    lv_obj_set_pos(touch_area, 0, 0);
    lv_obj_set_size(touch_area, test_display_width(), test_display_height());
    lv_obj_set_scrollable(touch_area, false);
    lv_obj_set_style_bg_color(touch_area, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(touch_area, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(touch_area, lv_color_white(), 0);
    /* Draw after the overlays so controls never hide sampled points. */
    lv_obj_add_event_cb(touch_area, draw_history, LV_EVENT_DRAW_POST_END, NULL);
    status = label(touch_area, titles[TOUCH]);
    lv_obj_align(status, LV_ALIGN_TOP_LEFT, 0, 0);
    info = label(touch_area, "");
    lv_obj_align(info, LV_ALIGN_TOP_LEFT, 0, 24);
    touch_hold_button(T("Hold: Clear", "长按清空"), clear_event, LV_ALIGN_BOTTOM_LEFT);
    stop_button = touch_hold_button(T("Hold: Back", "长按返回"), back_event, LV_ALIGN_BOTTOM_RIGHT);
    memset(&history, 0, sizeof(history));
    drawing = true;
}
static void ui_menu(void)
{
    reset_screen();
    menu = lv_obj_create(lv_screen_active());
    lv_obj_set_size(menu, lv_pct(100), lv_pct(100));
    lv_obj_set_style_pad_all(menu, 8, 0);
    lv_obj_set_flex_flow(menu, LV_FLEX_FLOW_COLUMN);
    label(menu, T("Board function tests", "功能测试"));
    label(menu, g_esp_board_info.name);
    if (result.detail[0])
        label(menu, result.detail);
    if (test_display_has_touch() && !test_display_touch_ready())
        label(menu, T("Touch initialization failed", "触摸初始化失败"));
    for (int i = 0; i < ITEM_COUNT; i++)
        if (supported[i])
            button(menu, titles[i], select_event, (void *)(uintptr_t)i);
}
static void finish(esp_err_t err, bool was_cancelled)
{
    busy = false;
    drawing = false;
    const char *summary = was_cancelled   ? T("Cancelled", "已取消")
                          : err == ESP_OK ? T("Test completed", "测试完成")
                                          : T("Test failed", "测试失败");
    ESP_LOGI("board_test", "%s: %s; %s", titles[current], summary, result.detail);
    if (was_cancelled) {
        snprintf(result.detail, sizeof(result.detail), "%s", summary);
        ui_menu();
    } else if (current == SCREEN) {
        snprintf(result.detail, sizeof(result.detail), "%s: %s", titles[current], summary);
        ui_menu();
    } else {
        lv_label_set_text(status, summary);
        lv_label_set_text(info, result.detail);
        if (current == SD && err == ESP_OK) {
            if (!result.count)
                label(page, T("No directories", "空目录"));
            for (size_t i = 0; i < result.count; i++)
                label(page, result.names[i]);
        }
        if (stop_button) {
            lv_obj_remove_state(stop_button, LV_STATE_DISABLED);
            lv_label_set_text(lv_obj_get_child(stop_button, 0), T("Back", "返回"));
        }
    }
    next_auto = esp_timer_get_time() + 3000000;
}
static void worker(void *arg)
{
    (void)arg;
    item_t job;
    result_t out;
    for (;;) {
        xQueueReceive(jobs, &job, portMAX_DELAY);
        memset(&out, 0, sizeof(out));
        if (job == SD)
            out.err = test_storage_sd(out.names, &out.count, &cancelled, out.detail, sizeof(out.detail));
        else {
            out.err = ESP_OK;
            if (job == SPEAKER)
                out.err = test_storage_mount_audio();
            if (out.err == ESP_OK)
                out.err = test_audio_run(job == RECORD, &cancelled, out.detail, sizeof(out.detail));
            else
                snprintf(out.detail, sizeof(out.detail), "SPIFFS: %s (0x%x)", esp_err_to_name(out.err),
                         (unsigned)out.err);
        }
        out.cancelled = atomic_load(&cancelled);
        xQueueSend(results, &out, portMAX_DELAY);
    }
}
#if TEST_HAS_GPIO_BOOT
static void update_boot_lamp(int level)
{
    boot_level = level;
    lv_obj_set_style_bg_color(boot_lamp, lv_color_hex(level ? 0x30e060 : 0x303840), 0);
    lv_obj_set_style_shadow_width(boot_lamp, level ? 12 : 0, 0);
    lv_label_set_text_fmt(info, "GPIO %d: %d -> %d", boot_gpio->gpio_num, boot_initial, level);
}
static void make_boot_lamp(int level)
{
    lv_obj_t *row = lv_obj_create(page);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, lv_pct(100), 68);
    lv_obj_set_scrollable(row, false);
    lv_obj_move_to_index(row, 3);
    boot_lamp = lv_obj_create(row);
    lv_obj_remove_style_all(boot_lamp);
    lv_obj_set_size(boot_lamp, 48, 48);
    lv_obj_center(boot_lamp);
    lv_obj_set_style_radius(boot_lamp, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(boot_lamp, LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_color(boot_lamp, lv_color_hex(0x30e060), 0);
    lv_obj_set_style_shadow_opa(boot_lamp, LV_OPA_60, 0);
    lv_obj_set_clickable(boot_lamp, false);
    lv_obj_set_scrollable(boot_lamp, false);
    update_boot_lamp(level);
}
static esp_err_t prepare_boot(void)
{
    dev_button_config_t *cfg = NULL;
    esp_err_t err = esp_board_manager_get_device_config("button_boot", (void **)&cfg);
    if (err != ESP_OK || !cfg)
        return err == ESP_OK ? ESP_ERR_INVALID_STATE : err;
    if (strcmp(cfg->sub_type, "gpio"))
        return ESP_ERR_NOT_SUPPORTED;
    void *handle = NULL;
    esp_board_manager_get_device_handle("button_boot", &handle);
    if (!handle) {
        err = esp_board_manager_init_device_by_name("button_boot");
        if (err != ESP_OK)
            return err;
    }
    return esp_board_manager_get_periph_handle(cfg->sub_cfg.gpio.gpio_name, (void **)&boot_gpio);
}
#endif
static void start_test(item_t item)
{
    if (busy || !supported[item])
        return;
    current = item;
    busy = true;
    worker_active = false;
    atomic_store(&cancelled, false);
    memset(&result, 0, sizeof(result));
    started = esp_timer_get_time();
    make_page(titles[item]);
    stop_button = button(page, T("Stop and back", "停止并返回"), back_event, NULL);
    if (item == SCREEN) {
        reset_screen();
        color_index = 0;
        lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(colors[0]), 0);
    } else if (item == TOUCH) {
        if (!test_display_touch_ready()) {
            snprintf(result.detail, sizeof(result.detail), "%s",
                     T("Touch initialization failed", "触摸初始化失败"));
            finish(ESP_ERR_INVALID_STATE, false);
            return;
        }
        make_touch_page();
    } else if (item == STRIP || item == KNOB) {
        lv_obj_set_height(stop_button, 36);
        strip_active = item == STRIP;
        knob_active = item == KNOB;
        esp_err_t err = item == STRIP ? test_strip_start() : test_knob_start();
        if (err != ESP_OK) {
            char detail[64];
            snprintf(detail, sizeof(detail), "Init: %s", esp_err_to_name(err));
            accessory_finish(err, detail);
            return;
        }
        if (item == STRIP) {
            hsv_values[0] = 0;
            hsv_values[1] = 100;
            hsv_values[2] = 20;
            if (!automatic)
                make_hsv_controls();
            apply_hsv();
        } else {
            knob_count = knob_direction = 0;
            make_knob_dial();
            lv_label_set_text(info, T("Steps: 0\nWaiting for rotation", "步数: 0\n等待旋转"));
        }
#if TEST_HAS_GPIO_BOOT
    } else if (item == BOOT) {
        esp_err_t err = prepare_boot();
        if (err != ESP_OK || !boot_gpio) {
            snprintf(result.detail, sizeof(result.detail), "BOOT: %s", esp_err_to_name(err));
            finish(err == ESP_OK ? ESP_ERR_INVALID_STATE : err, false);
            return;
        }
        boot_initial = boot_candidate = gpio_get_level(boot_gpio->gpio_num);
        boot_candidate_since = started;
        make_boot_lamp(boot_initial);
#endif
    } else {
        worker_active = true;
        xQueueSend(jobs, &item, 0);
    }
}
static void draw_history(lv_event_t *event)
{
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_color = lv_color_white();
    dsc.bg_opa = LV_OPA_COVER;
    dsc.radius = LV_RADIUS_CIRCLE;
    for (size_t i = 0; i < history.count; i++) {
        lv_area_t dot = {history.points[i].x - 2, history.points[i].y - 2,
                         history.points[i].x + 2, history.points[i].y + 2};
        lv_draw_rect(layer, &dsc, &dot);
    }
}
static void draw_touch(void)
{
    test_touch_point_t points[10];
    size_t count = 0;
    test_display_read_points(points, 10, &count);
    char coords[240] = {0};
    size_t used = 0;
    for (size_t i = 0; i < count; i++) {
        int n = snprintf(coords + used, sizeof(coords) - used, "%u: %d,%d%s", (unsigned)i + 1, points[i].x,
                         points[i].y, i + 1 < count ? "  " : "");
        if (n > 0 && (size_t)n < sizeof(coords) - used)
            used += (size_t)n;
        test_history_add(&history, points[i].x, points[i].y);
    }
    lv_label_set_text(info, coords);
    lv_obj_invalidate(touch_area);
}
static void tick(lv_timer_t *timer)
{
    (void)timer;
    int64_t now = esp_timer_get_time();
    if (worker_active && xQueueReceive(results, &result, 0) == pdTRUE) {
        worker_active = false;
        finish(result.err, result.cancelled);
    }
    if (busy && current == SCREEN) {
        int next = (int)((now - started) / 1000000);
        if (next >= 5)
            finish(ESP_OK, false);
        else if (next != color_index) {
            color_index = next;
            lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(colors[next]), 0);
        }
    } else if (busy && drawing)
        draw_touch();
    else if (current == STRIP && strip_active && busy) {
        if (automatic) {
            int elapsed = (int)((now - started) / 1000);
            if (elapsed >= 5000)
                accessory_finish(ESP_OK, T("Test completed", "测试完成"));
            else if (hsv_values[0] != elapsed * 359 / 5000) {
                hsv_values[0] = elapsed * 359 / 5000;
                apply_hsv();
            }
        } else if (now - started >= 5000000) {
            finish(ESP_OK, false);
            apply_hsv();
        }
    } else if (current == KNOB && knob_active) {
        int count, direction;
        test_knob_read(&count, &direction);
        if (count != knob_count || direction != knob_direction) {
            knob_count = count;
            knob_direction = direction;
            update_knob_dial(count);
            if (busy && direction)
                accessory_finish(ESP_OK, T("Test completed", "测试完成"));
            lv_label_set_text_fmt(info, T("Steps: %d\n%s", "步数: %d\n%s"), count,
                                  direction > 0 ? T("Clockwise", "顺时针") :
                                  direction < 0 ? T("Counterclockwise", "逆时针") :
                                                  T("Waiting for rotation", "等待旋转"));
        } else if (busy && automatic && now - started >= 5000000) {
            esp_err_t err = close_accessories();
            if (err != ESP_OK)
                accessory_finish(err, esp_err_to_name(err));
            else {
                busy = false;
                lv_label_set_text(status, T("Not triggered", "未触发"));
                next_auto = now + 3000000;
            }
        }
    }
#if TEST_HAS_GPIO_BOOT
    else if (current == BOOT && boot_gpio && boot_lamp && (busy || !automatic)) {
        int level = gpio_get_level(boot_gpio->gpio_num);
        if (level != boot_level)
            update_boot_lamp(level);
        if (level != boot_candidate) {
            boot_candidate = level;
            boot_candidate_since = now;
        }
        if (busy && level != boot_initial && now - boot_candidate_since >= 30000) {
            snprintf(result.detail, sizeof(result.detail), "GPIO %d: %d -> %d", boot_gpio->gpio_num,
                     boot_initial, level);
            finish(ESP_OK, false);
        } else if (busy && automatic && now - started >= 5000000) {
            busy = false;
            lv_label_set_text(status, T("Not triggered", "未触发"));
            next_auto = now + 3000000;
        }
    }
#endif
    if (automatic && !busy && now >= next_auto) {
        esp_err_t err = close_accessories();
        if (err != ESP_OK) {
            accessory_finish(err, esp_err_to_name(err));
            return;
        }
        for (int n = 0; n < ITEM_COUNT; n++) {
            item_t item = (item_t)auto_next;
            auto_next = (auto_next + 1) % ITEM_COUNT;
            if (supported[item] && item != TOUCH) {
                start_test(item);
                break;
            }
        }
    }
}
void app_main(void)
{
    esp_board_manager_print_board_info();
    esp_err_t err = test_display_init();
    if (err != ESP_OK) {
        ESP_LOGE("board_test", "Display: %s", esp_err_to_name(err));
        return;
    }
    supported[SCREEN] = true;
    supported[TOUCH] = test_display_has_touch();
    supported[RECORD] = test_audio_has_input();
    supported[SPEAKER] = test_audio_has_output();
    supported[STRIP] = test_strip_supported();
    supported[KNOB] = test_knob_supported();
#if CONFIG_ESP_BOARD_DEV_FS_FAT_SUPPORT
    supported[SD] = esp_board_manager_check_name("fs_sdcard");
#endif
#if TEST_HAS_GPIO_BOOT
    supported[BOOT] = esp_board_manager_check_name("button_boot");
#endif
    automatic = !supported[TOUCH];
    jobs = xQueueCreate(1, sizeof(item_t));
    results = xQueueCreate(1, sizeof(result_t));
    if (!jobs || !results || xTaskCreate(worker, "test_worker", 8192, NULL, 4, NULL) != pdPASS) {
        ESP_LOGE("board_test", "Worker allocation failed");
        return;
    }
    if (!test_display_lock(-1))
        return;
#ifdef CONFIG_GUITION_TEST_LANGUAGE_CHINESE
    lv_obj_set_style_text_font(lv_screen_active(), &test_font_chinese, 0);
#endif
    ui_menu();
    next_auto = esp_timer_get_time() + 3000000;
    lv_timer_create(tick, 30, NULL);
    test_display_unlock();
}
