#include <assert.h>
#include <stdlib.h>
#include "../../main/app_main.c"

/* The application, point history and rendering are real; only hardware/RTOS
 * boundaries are replaced. No background worker runs in this test. */
static test_touch_point_t adapter_points[10];
static size_t adapter_count;
static lv_indev_data_t pointer_data;
static lv_display_t *display;
static lv_indev_t *pointer;
static uint16_t *frame;
static int width, height;
static unsigned flush_count;

int64_t esp_timer_get_time(void) { return (int64_t)lv_tick_get() * 1000; }
esp_err_t test_display_init(void) { return ESP_OK; }
bool test_display_has_touch(void) { return true; }
bool test_display_touch_ready(void) { return true; }
int test_display_width(void) { return width; }
int test_display_height(void) { return height; }
bool test_display_lock(int timeout) { (void)timeout; return true; }
void test_display_unlock(void) {}
void test_display_read_points(test_touch_point_t *points, size_t capacity, size_t *count)
{
    *count = adapter_count < capacity ? adapter_count : capacity;
    memcpy(points, adapter_points, *count * sizeof(*points));
}
bool test_audio_has_output(void) { return false; }
bool test_audio_has_input(void) { return false; }
#ifndef TEST_ACCESSORY_MOCKS
bool test_strip_supported(void) { return false; }
esp_err_t test_strip_start(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t test_strip_set_hsv(uint16_t h, uint8_t s, uint8_t v)
{
    (void)h; (void)s; (void)v;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t test_strip_stop(void) { return ESP_OK; }
bool test_knob_supported(void) { return false; }
esp_err_t test_knob_start(void) { return ESP_ERR_NOT_SUPPORTED; }
void test_knob_read(int *count, int *direction) { *count = *direction = 0; }
esp_err_t test_knob_stop(void) { return ESP_OK; }
#endif
esp_err_t test_audio_run(bool record, const atomic_bool *cancel, char *detail, size_t size)
{
    (void)record; (void)cancel; (void)detail; (void)size;
    assert(!"Unexpected audio worker");
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t test_storage_mount_audio(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t test_storage_sd(char names[TEST_DIRECTORY_LIMIT][TEST_NAME_SIZE], size_t *count,
                          const atomic_bool *cancel, char *detail, size_t size)
{
    (void)names; (void)count; (void)cancel; (void)detail; (void)size;
    assert(!"Unexpected storage worker");
    return ESP_ERR_NOT_SUPPORTED;
}

static void flush(lv_display_t *disp, const lv_area_t *area, uint8_t *pixels)
{
    assert(area->x1 == 0 && area->y1 == 0);
    assert(area->x2 == width - 1 && area->y2 == height - 1);
    assert(pixels == (uint8_t *)frame);
    ++flush_count;
    lv_display_flush_ready(disp);
}

static void read_pointer(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    *data = pointer_data;
}

static void render(void)
{
    lv_obj_update_layout(lv_screen_active());
    unsigned before = flush_count;
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(display);
    assert(flush_count > before);
}

static void add_point(int x, int y)
{
    adapter_points[0] = (test_touch_point_t){x, y};
    adapter_count = 1;
    draw_touch();
}

static void assert_white(int x, int y)
{
    assert(x >= 0 && x < width && y >= 0 && y < height);
    if (frame[(size_t)y * width + x] != UINT16_MAX) {
        fprintf(stderr, "%dx%d: point %d,%d covered: pixel 0x%04x\n",
                width, height, x, y, frame[(size_t)y * width + x]);
        abort();
    }
}

static lv_obj_t *find_clear_button(lv_obj_t *root)
{
    if (root != stop_button && lv_obj_check_type(root, &lv_button_class)) return root;
    for (uint32_t i = 0; i < lv_obj_get_child_count(root); ++i) {
        lv_obj_t *found = find_clear_button(lv_obj_get_child(root, i));
        if (found) return found;
    }
    return NULL;
}

static lv_point_t center(lv_obj_t *obj)
{
    lv_area_t bounds;
    lv_obj_get_coords(obj, &bounds);
    return (lv_point_t){(bounds.x1 + bounds.x2) / 2, (bounds.y1 + bounds.y2) / 2};
}

static lv_point_t unpainted_point(lv_obj_t *obj)
{
    lv_area_t bounds;
    lv_obj_get_coords(obj, &bounds);
    /* Choose a visibly nonwhite pixel inside the overlay, so its caption
     * cannot make a missing/covered dot look like a passing render. */
    for (int y = bounds.y1 + 5; y <= bounds.y2 - 5; ++y) {
        for (int x = bounds.x1 + 5; x <= bounds.x2 - 5; ++x) {
            if (x >= 0 && x < width && y >= 0 && y < height &&
                frame[(size_t)y * width + x] != UINT16_MAX) {
                return (lv_point_t){x, y};
            }
        }
    }
    assert(!"Overlay must expose a nonwhite pixel before the point is drawn");
    return (lv_point_t){0, 0};
}

static void press(lv_point_t point)
{
    pointer_data.point = point;
    pointer_data.state = LV_INDEV_STATE_PRESSED;
    lv_tick_inc(20);
    add_point(point.x, point.y);
    lv_indev_read(pointer);
}

static void release(void)
{
    pointer_data.state = LV_INDEV_STATE_RELEASED;
    adapter_count = 0;
    lv_tick_inc(20);
    lv_indev_read(pointer);
}

static void check_fullscreen_points(void)
{
    lv_area_t bounds;
    lv_obj_get_coords(touch_area, &bounds);
    assert(bounds.x1 == 0 && bounds.y1 == 0);
    assert(bounds.x2 == width - 1 && bounds.y2 == height - 1);
    const test_touch_point_t edges[] = {
        {0, 0}, {width - 1, 0}, {0, height - 1}, {width - 1, height - 1},
        {width / 2, 0}, {width / 2, height - 1},
    };
    adapter_count = sizeof(edges) / sizeof(edges[0]);
    memcpy(adapter_points, edges, sizeof(edges));
    draw_touch();
    assert(history.count == adapter_count);
    lv_obj_t *clear = find_clear_button(touch_area);
    assert(clear);
    render();
    lv_point_t overlays[] = {unpainted_point(stop_button), unpainted_point(clear),
                            unpainted_point(info)};
    for (size_t i = 0; i < sizeof(overlays) / sizeof(overlays[0]); ++i) {
        add_point(overlays[i].x, overlays[i].y);
    }
    render();
    for (size_t i = 0; i < sizeof(edges) / sizeof(edges[0]); ++i) {
        assert_white(edges[i].x, edges[i].y);
    }
    for (size_t i = 0; i < sizeof(overlays) / sizeof(overlays[0]); ++i) {
        assert_white(overlays[i].x, overlays[i].y);
    }
    /* Also exercise actual occlusion rather than relying on transparent
     * control styles: points must remain above descendant backgrounds. */
    lv_obj_t *controls[] = {stop_button, clear, info};
    for (size_t i = 0; i < sizeof(controls) / sizeof(controls[0]); ++i) {
        lv_obj_set_style_bg_color(controls[i], lv_color_hex(0x204060), 0);
        lv_obj_set_style_bg_opa(controls[i], LV_OPA_COVER, 0);
    }
    render();
    for (size_t i = 0; i < sizeof(overlays) / sizeof(overlays[0]); ++i) {
        assert_white(overlays[i].x, overlays[i].y);
    }
}

static void check_raw_history(void)
{
    clear_event(NULL);
    for (int i = 0; i < 205; ++i) {
        /* Alternate negative and beyond-display samples: neither may be
         * rejected, clamped, translated or scaled by the application. */
        add_point(i & 1 ? -i - 7 : width + i + 3,
                  i & 1 ? height + i + 11 : -i - 13);
    }
    assert(history.count == TEST_POINT_LIMIT && history.next == 5);
    for (int i = 5; i < 205; ++i) {
        test_model_point_t point = history.points[i % TEST_POINT_LIMIT];
        assert(point.x == (i & 1 ? -i - 7 : width + i + 3));
        assert(point.y == (i & 1 ? height + i + 11 : -i - 13));
    }
    render();
}

static void check_button_events(void)
{
    clear_event(NULL);
    lv_obj_t *clear = find_clear_button(touch_area);
    assert(clear);
    press(center(clear));
    release();
    assert(busy && drawing && history.count == 1);
    press(center(stop_button));
    release();
    assert(busy && drawing && history.count == 2);
    press(center(clear));
    lv_tick_inc(700);
    lv_indev_read(pointer);
    assert(busy && drawing && history.count == 0);
    release();
    press(center(stop_button));
    lv_tick_inc(700);
    lv_indev_read(pointer);
    assert(!busy && !drawing && touch_area == NULL);
    release();
    render();
}

static void run_size(int w, int h)
{
    width = w;
    height = h;
    frame = calloc((size_t)width * height, sizeof(*frame));
    assert(frame);
    display = lv_display_create(width, height);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display, frame, NULL, (size_t)width * height * sizeof(*frame),
                           LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(display, flush);
    pointer = lv_indev_create();
    lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(pointer, display);
    lv_indev_set_read_cb(pointer, read_pointer);
    lv_indev_set_long_press_time(pointer, 500);
    supported[TOUCH] = true;
    automatic = false;
    busy = false;
    memset(&pointer_data, 0, sizeof(pointer_data));
    uint32_t initial_events = lv_obj_get_event_count(lv_screen_active());
    uint32_t touch_events = 0;
    for (unsigned entry = 0; entry < 2; ++entry) {
        start_test(TOUCH);
        assert(busy && drawing && history.count == 0);
        if (entry == 0) touch_events = lv_obj_get_event_count(touch_area);
        assert(lv_obj_get_event_count(touch_area) == touch_events);
        render();
        check_fullscreen_points();
        check_raw_history();
        check_button_events();
        assert(lv_obj_get_event_count(lv_screen_active()) == initial_events);
    }
    lv_indev_delete(pointer);
    lv_display_delete(display);
    free(frame);
    printf("Full-screen raw touch rendering and long-press controls %dx%d: PASS\n", w, h);
}

int main(void)
{
    lv_init();
    run_size(240, 240);
    run_size(240, 320);
    run_size(320, 480);
    run_size(480, 272);
    run_size(480, 480);
    run_size(800, 480);
    run_size(1024, 600);
    run_size(1280, 800);
    lv_deinit();
    return 0;
}
