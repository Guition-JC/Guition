#pragma once
#include "lvgl.h"

static inline bool test_display_enable_full_refresh(lv_display_t *display)
{
    lv_draw_buf_t *buffer = lv_display_get_buf_active(display);
    if (!buffer || buffer->data_size < buffer->header.stride *
                                      (uint32_t)lv_display_get_vertical_resolution(display)) {
        return false;
    }
    lv_display_set_render_mode(display, LV_DISPLAY_RENDER_MODE_FULL);
    return true;
}
