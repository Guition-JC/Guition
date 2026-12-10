/* Exercise the real application and LVGL; replace accessory hardware only. */
#include <limits.h>
#define TEST_ACCESSORY_MOCKS 1
#define main touch_regression_main
#include "test_touch_fullscreen.c"
#undef main

static bool has_strip, has_knob, strip_open, knob_open;
static esp_err_t start_error, write_error, stop_error;
static unsigned strip_writes, strip_stops, knob_stops;
static uint16_t last_h;
static uint8_t last_s, last_v;
static int input_count, input_direction;

bool test_strip_supported(void) { return has_strip; }
bool test_knob_supported(void) { return has_knob; }
esp_err_t test_strip_start(void)
{
    assert(!strip_open);
    if (start_error) return start_error;
    strip_open = true;
    return ESP_OK;
}
esp_err_t test_strip_set_hsv(uint16_t h, uint8_t s, uint8_t v)
{
    assert(strip_open && h <= 359);
    ++strip_writes;
    last_h = h; last_s = s; last_v = v;
    return write_error;
}
esp_err_t test_strip_stop(void)
{
    if (!strip_open) return ESP_OK;
    ++strip_stops;
    if (stop_error) return stop_error;
    strip_open = false;
    return ESP_OK;
}
esp_err_t test_knob_start(void)
{
    assert(!knob_open);
    if (start_error) return start_error;
    knob_open = true;
    input_count = input_direction = 0;
    return ESP_OK;
}
void test_knob_read(int *count, int *direction)
{
    assert(knob_open);
    *count = input_count; *direction = input_direction;
}
esp_err_t test_knob_stop(void)
{
    if (!knob_open) return ESP_OK;
    ++knob_stops;
    if (stop_error) return stop_error;
    knob_open = false;
    return ESP_OK;
}

static void advance(uint32_t milliseconds)
{
    lv_tick_inc(milliseconds);
    tick(NULL);
}
static bool caption_present(lv_obj_t *root, const char *text)
{
    if (lv_obj_check_type(root, &lv_label_class) && !strcmp(lv_label_get_text(root), text))
        return true;
    for (uint32_t i = 0; i < lv_obj_get_child_count(root); ++i)
        if (caption_present(lv_obj_get_child(root, i), text)) return true;
    return false;
}
static lv_area_t assert_screen_visible(lv_obj_t *obj)
{
    lv_area_t b, p;
    lv_obj_get_coords(obj, &b);
    lv_obj_get_coords(page, &p);
    assert(b.x1 >= p.x1 && b.y1 >= p.y1 && b.x2 <= p.x2 && b.y2 <= p.y2);
    assert(b.x1 >= 0 && b.y1 >= 0 && b.x2 < width && b.y2 < height);
    return b;
}
static void assert_controls_visible(void)
{
    render();
    assert(lv_obj_get_width(page) == width && lv_obj_get_height(page) == height);
    lv_area_t prior;
    lv_obj_get_coords(info, &prior);
    for (unsigned i = 0; i < 3; ++i) {
        lv_area_t slider = assert_screen_visible(hsv_sliders[i]);
        lv_area_t label_bounds = assert_screen_visible(hsv_labels[i]);
        assert(slider.y1 > prior.y2);
        assert(label_bounds.x2 < slider.x1);
        assert(lv_slider_get_min_value(hsv_sliders[i]) == 0);
        assert(lv_slider_get_max_value(hsv_sliders[i]) == (i ? 100 : 359));
        prior = slider;
    }
    lv_area_t back = assert_screen_visible(stop_button);
    assert(back.y1 > prior.y2);
}
static void change_slider(unsigned index, int value)
{
    lv_slider_set_value(hsv_sliders[index], value, LV_ANIM_OFF);
    lv_obj_send_event(hsv_sliders[index], LV_EVENT_VALUE_CHANGED, NULL);
}
static void check_menu(void)
{
    has_strip = has_knob = false;
    app_main();
    assert(!supported[STRIP] && !supported[KNOB]);
    assert(!caption_present(menu, titles[STRIP]) && !caption_present(menu, titles[KNOB]));
    has_knob = true;
    app_main();
    assert(!caption_present(menu, titles[STRIP]) && caption_present(menu, titles[KNOB]));
    has_strip = true;
    app_main();
    assert(caption_present(menu, titles[STRIP]) && caption_present(menu, titles[KNOB]));
    render();
    assert(lv_obj_get_width(menu) == width && lv_obj_get_height(menu) == height);
}
static void assert_hsv_colors(void)
{
    lv_color_t expected = lv_color_hsv_to_rgb(hsv_values[0], hsv_values[1], hsv_values[2]);
    for (unsigned i = 0; i < 3; ++i) {
        assert(lv_color_eq(lv_obj_get_style_bg_color(hsv_sliders[i], LV_PART_INDICATOR), expected));
        assert(lv_color_eq(lv_obj_get_style_bg_color(hsv_sliders[i], LV_PART_KNOB), expected));
        assert(lv_obj_get_style_outline_width(hsv_sliders[i], LV_PART_KNOB) > 0);
    }
}
static void check_strip_manual(void)
{
    automatic = false;
    start_test(STRIP);
    assert(busy && strip_active && strip_open);
    assert(last_h == 0 && last_s == 255 && last_v == 51);
    assert_hsv_colors();
    assert_controls_visible();
    change_slider(0, 120);
    assert_hsv_colors();
    change_slider(0, 359);
    assert_hsv_colors();
    change_slider(1, 50);
    assert_hsv_colors();
    change_slider(2, 100);
    assert_hsv_colors();
    assert(last_h == 359 && last_s == 128 && last_v == 255);
    advance(5000);
    assert(!busy && strip_active && strip_open);
    assert(!strcmp(lv_label_get_text(status), T("Test completed", "测试完成")));
    change_slider(2, 0);
    assert(last_v == 0);
    assert_hsv_colors();
    unsigned before = strip_stops;
    back_event(NULL);
    assert(!strip_active && !strip_open && strip_stops == before + 1);
    advance(30);
}
static void check_strip_automatic(void)
{
    automatic = true;
    start_test(STRIP);
    advance(2500);
    assert(last_h == 179 && last_s == 255 && last_v == 51 && busy);
    advance(2499);
    assert(last_h == 358 && busy);
    advance(1);
    assert(!busy && !strip_active && !strip_open);
    assert(!strcmp(lv_label_get_text(status), T("Test completed", "测试完成")));
    assert(next_auto == esp_timer_get_time() + 3000000);
    back_event(NULL);
}
static void check_knob(void)
{
    automatic = false;
    start_test(KNOB);
    assert(knob_open && busy);
    render();
    assert_screen_visible(stop_button);
    lv_area_t dial_bounds = assert_screen_visible(knob_dial);
    assert(!lv_obj_is_clickable(knob_dial));
    assert(lv_arc_get_value(knob_dial) == 0);
    assert(strstr(lv_label_get_text(info), T("Waiting", "等待")));
    advance(300);
    assert(lv_arc_get_value(knob_dial) == 0);
    int cx = dial_bounds.x1 + lv_obj_get_width(knob_dial) / 2;
    int cy = dial_bounds.y1 + lv_obj_get_height(knob_dial) / 2;
    int radius = lv_obj_get_width(knob_dial) / 2 - 4;
    uint16_t green = lv_color_to_u16(lv_color_hex(0x30e060));
    uint16_t gray = lv_color_to_u16(lv_color_hex(0x465460));
    assert(frame[(size_t)(cy - radius) * width + cx] == green);
    input_count = 6; input_direction = 1;
    advance(30);
    render();
    assert(lv_arc_get_value(knob_dial) == 90);
    assert(frame[(size_t)cy * width + cx + radius] == green);
    assert(frame[(size_t)(cy - radius) * width + cx] == gray);
    input_count = -6; input_direction = -1;
    advance(30);
    render();
    assert(lv_arc_get_value(knob_dial) == 270);
    assert(frame[(size_t)cy * width + cx - radius] == green);
    assert(frame[(size_t)cy * width + cx + radius] == gray);
    input_count = 24; input_direction = 1;
    advance(30);
    assert(lv_arc_get_value(knob_dial) == 0);
    input_count = -25; input_direction = -1;
    advance(30);
    assert(lv_arc_get_value(knob_dial) == 345);
    input_count = INT_MAX; input_direction = 1;
    advance(30);
    assert(lv_arc_get_value(knob_dial) == 105);
    input_count = INT_MIN; input_direction = -1;
    advance(30);
    assert(lv_arc_get_value(knob_dial) == 240);
    input_count = 3; input_direction = 1;
    advance(30);
    assert(!busy && knob_open && knob_active);
    assert(strstr(lv_label_get_text(info), T("Steps: 3", "步数: 3")));
    assert(strstr(lv_label_get_text(info), T("Clockwise", "顺时针")));
    input_count = -2; input_direction = -1;
    advance(30);
    assert(strstr(lv_label_get_text(info), T("Steps: -2", "步数: -2")));
    assert(strstr(lv_label_get_text(info), T("Counterclockwise", "逆时针")));
    unsigned before = knob_stops;
    back_event(NULL);
    assert(!knob_active && !knob_open && !knob_dial && knob_stops == before + 1);
    advance(30);
    automatic = true;
    start_test(KNOB);
    assert(lv_arc_get_value(knob_dial) == 0);
    advance(4999);
    assert(busy && knob_open);
    advance(1);
    assert(!busy && !knob_open && !knob_active);
    assert(!strcmp(lv_label_get_text(status), T("Not triggered", "未触发")));
    back_event(NULL);
    start_test(KNOB);
    input_count = 0; input_direction = -1; /* Opposite turns can net zero steps. */
    advance(30);
    assert(!busy && !knob_open);
    assert(!strcmp(lv_label_get_text(status), T("Test completed", "测试完成")));
    back_event(NULL);
}
static void check_automatic_stop_retry(void)
{
    automatic = true;
    auto_next = KNOB;
    start_test(STRIP);
    stop_error = ESP_ERR_INVALID_STATE;
    advance(5000);
    assert(!busy && strip_active && strip_open && current == STRIP);
    assert(!strcmp(lv_label_get_text(status), T("Test failed", "测试失败")));
    unsigned stops_before = strip_stops;
    advance(3000);
    assert(strip_stops > stops_before);
    assert(!busy && current == STRIP && strip_open && !knob_open);
    stop_error = ESP_OK;
    advance(3000);
    assert(!strip_open && !strip_active && current == KNOB);
    assert(busy && knob_open && knob_active);
    back_event(NULL);
    assert(!knob_open && !knob_active);
    automatic = false;
}
static void check_errors(void)
{
    automatic = false;
    start_error = ESP_ERR_INVALID_STATE;
    start_test(STRIP);
    assert(!busy && !strip_open && !strip_active);
    assert(strstr(lv_label_get_text(info), "Init:"));
    back_event(NULL);
    start_test(KNOB);
    assert(!busy && !knob_open && !knob_active);
    back_event(NULL);
    start_error = ESP_OK;
    write_error = ESP_ERR_INVALID_STATE;
    start_test(STRIP);
    assert(!busy && !strip_active && !strip_open);
    assert(strstr(lv_label_get_text(info), "HSV:"));
    back_event(NULL);
    write_error = ESP_OK;
    start_test(STRIP);
    stop_error = ESP_ERR_INVALID_STATE;
    back_event(NULL);
    assert(strip_open && strip_active && !busy);
    assert(strstr(lv_label_get_text(info), "Stop:"));
    stop_error = ESP_OK;
    back_event(NULL);
    assert(!strip_open && !strip_active);
    start_test(KNOB);
    stop_error = ESP_ERR_INVALID_STATE;
    back_event(NULL);
    assert(knob_open && knob_active && !busy);
    stop_error = ESP_OK;
    back_event(NULL);
    assert(!knob_open && !knob_active);
}
int main(void)
{
    lv_init();
    width = height = 360;
    frame = calloc((size_t)width * height, sizeof(*frame));
    assert(frame);
    display = lv_display_create(width, height);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display, frame, NULL, (size_t)width * height * sizeof(*frame),
                           LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(display, flush);
    check_menu();
    check_strip_manual();
    check_strip_automatic();
    check_knob();
    check_automatic_stop_retry();
    check_errors();
    lv_display_delete(display);
    free(frame);
    lv_deinit();
    puts("HSV colors, full-screen layout, rotating knob marker, automatic timing and errors: PASS");
    return 0;
}
