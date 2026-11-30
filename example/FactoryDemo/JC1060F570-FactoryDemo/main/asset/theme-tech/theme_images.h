#pragma once

#include "lvgl.h"

/* LVGL RGB565A8 stores the RGB565 plane first and the alpha plane after it. */
#define THEME_IMAGE_BYTES(width, height) ((width) * (height) * 3)

#define THEME_IMAGE(name, width, height, pixels)        \
    const lv_image_dsc_t name = {                       \
        .header.magic = LV_IMAGE_HEADER_MAGIC,          \
        .header.cf = LV_COLOR_FORMAT_RGB565A8,          \
        .header.w = (width),                            \
        .header.h = (height),                           \
        .header.stride = (width) * 2,                   \
        .data_size = THEME_IMAGE_BYTES(width, height),  \
        .data = (pixels),                               \
    }
