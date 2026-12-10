#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../main/test_display_full_refresh.h"

static unsigned flushes;
static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels)
{
    assert(pixels);
    assert(area->x1 == 0 && area->y1 == 0 && area->x2 == 319 && area->y2 == 479);
    ++flushes;
    lv_display_flush_ready(display);
}

int main(void)
{
    lv_init();
    const size_t frame_size = 320 * 480 * 2;
    uint8_t *primary = malloc(frame_size);
    uint8_t *secondary = malloc(frame_size);
    assert(primary && secondary);
    for (unsigned buffers = 1; buffers <= 2; ++buffers) {
        lv_display_t *display = lv_display_create(320, 480);
        lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
        lv_display_set_buffers(display, primary, NULL, 320 * 10 * 2, LV_DISPLAY_RENDER_MODE_PARTIAL);
        assert(!test_display_enable_full_refresh(display));
        lv_display_set_buffers(display, primary, buffers == 2 ? secondary : NULL,
                               frame_size, LV_DISPLAY_RENDER_MODE_PARTIAL);
        assert(test_display_enable_full_refresh(display));
        lv_display_set_flush_cb(display, flush);
        lv_obj_t *object = lv_obj_create(lv_display_get_screen_active(display));
        lv_obj_set_size(object, 8, 8);
        lv_obj_set_pos(object, 21, 37);
        lv_refr_now(display);
        flushes = 0;
        for (unsigned i = 0; i < 5; ++i) {
            lv_obj_set_pos(object, 21 + i, 38 + i);
            lv_refr_now(display);
        }
        assert(flushes == 5);
        lv_display_delete(display);
    }
    free(primary);
    free(secondary);
    lv_deinit();
    puts("Small updates flush complete 320x480 frames; undersized buffers rejected: PASS");
}
