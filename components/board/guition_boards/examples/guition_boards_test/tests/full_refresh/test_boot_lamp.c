/* Reuse the real application/rendering harness with GPIO support enabled. */
#define main touch_regression_main
#include "test_touch_fullscreen.c"
#undef main

static int pin_level;
static periph_gpio_handle_t mock_gpio = {.gpio_num = 37};
static dev_button_config_t mock_button = {
    .sub_type = "gpio", .sub_cfg.gpio.gpio_name = "gpio_boot_test"
};
int gpio_get_level(int gpio_num)
{
    assert(gpio_num == 37);
    return pin_level;
}
esp_err_t esp_board_manager_get_device_config(const char *name, void **config)
{
    assert(strcmp(name, "button_boot") == 0);
    *config = &mock_button;
    return ESP_OK;
}
esp_err_t esp_board_manager_get_device_handle(const char *name, void **handle)
{
    assert(strcmp(name, "button_boot") == 0);
    *handle = &mock_button;
    return ESP_OK;
}
esp_err_t esp_board_manager_init_device_by_name(const char *name)
{
    (void)name;
    assert(!"Already initialized by Board Manager");
    return ESP_ERR_INVALID_STATE;
}
esp_err_t esp_board_manager_get_periph_handle(const char *name, void **handle)
{
    assert(strcmp(name, "gpio_boot_test") == 0);
    *handle = &mock_gpio;
    return ESP_OK;
}
bool esp_board_manager_check_name(const char *name)
{
    return strcmp(name, "button_boot") == 0;
}

static void assert_lamp(int level)
{
    render();
    assert(boot_lamp);
    lv_point_t p = center(boot_lamp);
    uint16_t expected = lv_color_to_u16(lv_color_hex(level ? 0x30e060 : 0x303840));
    assert(frame[(size_t)p.y * width + p.x] == expected);
    assert(lv_obj_get_style_shadow_width(boot_lamp, 0) == (level ? 12 : 0));
    assert(boot_level == level);
    char suffix[8];
    snprintf(suffix, sizeof(suffix), "-> %d", level);
    assert(strstr(lv_label_get_text(info), suffix));
    lv_area_t lamp_bounds, back_bounds;
    lv_obj_get_coords(boot_lamp, &lamp_bounds);
    lv_obj_get_coords(stop_button, &back_bounds);
    assert(lamp_bounds.x1 >= 0 && lamp_bounds.y1 >= 0);
    assert(lamp_bounds.x2 < width && lamp_bounds.y2 < height);
    assert(back_bounds.y1 > lamp_bounds.y2 && back_bounds.y2 < height);
}
static void sample(int level, uint32_t elapsed_ms)
{
    pin_level = level;
    lv_tick_inc(elapsed_ms);
    tick(NULL);
}
static void check_manual(int initial)
{
    automatic = false;
    pin_level = initial;
    start_test(BOOT);
    assert(busy);
    assert_lamp(initial);
    sample(!initial, 30);
    assert(busy); /* Lamp follows raw level before completion debounce. */
    assert_lamp(!initial);
    sample(initial, 10);
    assert(busy);
    sample(!initial, 10);
    sample(!initial, 29);
    assert(busy);
    sample(!initial, 1);
    assert(!busy);
    assert(strcmp(lv_label_get_text(status), "Test completed") == 0);
    assert_lamp(!initial);
    sample(initial, 30);
    assert_lamp(initial);
    sample(!initial, 30);
    assert_lamp(!initial);
    back_event(NULL);
    assert(!boot_lamp && !busy);
    sample(initial, 30); /* No access to a deleted lamp after leaving. */
}
int main(void)
{
    lv_init();
    width = height = 240;
    frame = calloc((size_t)width * height, sizeof(*frame));
    assert(frame);
    display = lv_display_create(width, height);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display, frame, NULL, (size_t)width * height * sizeof(*frame),
                           LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(display, flush);
    supported[BOOT] = true;
    check_manual(1);
    check_manual(0);
    automatic = true;
    pin_level = 1;
    start_test(BOOT);
    sample(1, 4999);
    assert(busy);
    sample(1, 1);
    assert(!busy);
    assert(strcmp(lv_label_get_text(status), "Not triggered") == 0);
    assert_lamp(1);
    back_event(NULL);
    pin_level = 1;
    start_test(BOOT);
    sample(0, 30);
    sample(0, 30);
    assert(!busy);
    assert(strcmp(lv_label_get_text(status), "Test completed") == 0);
    assert_lamp(0);
    assert(next_auto == esp_timer_get_time() + 3000000);
    back_event(NULL);
    automatic = false;
    pin_level = 0;
    start_test(BOOT);
    assert_lamp(0);
    back_event(NULL); /* Cancelling before a transition also clears the lamp. */
    assert(!boot_lamp && !busy);
    lv_display_delete(display);
    free(frame);
    lv_deinit();
    puts("BOOT lamp raw levels, debounce, continued observation, timeout and cleanup: PASS");
}
