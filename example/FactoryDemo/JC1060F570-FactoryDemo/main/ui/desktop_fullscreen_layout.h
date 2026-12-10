#pragma once

#include <stdbool.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    lv_obj_t *root;
    lv_obj_t *content;
    lv_obj_t *status;
} desktop_fullscreen_layout_t;

/** Create fullscreen content with an optional status row. Pass NULL to omit the row. */
bool desktop_fullscreen_layout_create(lv_obj_t *parent,
                                     lv_color_t canvas,
                                     const char *status,
                                     desktop_fullscreen_layout_t *layout);

/**
 * @brief Create a flex panel with percentage width and theme styling.
 * @param parent Parent object.
 * @param background Panel background color.
 * @param width_percent Panel width as a percentage of its parent.
 * @param radius Corner radius in pixels.
 * @param flow Flex flow for panel children.
 * @return Created panel object.
 */
lv_obj_t *desktop_fullscreen_layout_create_panel(lv_obj_t *parent,
                                               lv_color_t background,
                                               int32_t width_percent,
                                               int32_t radius,
                                               lv_flex_flow_t flow);

/**
 * @brief Apply shared panel colours and radius without changing geometry.
 * @param object Panel to style.
 * @param background Panel background color.
 * @param radius Corner radius in pixels.
 */
void desktop_fullscreen_layout_style_panel(lv_obj_t *object,
                                         lv_color_t background,
                                         int32_t radius);

#ifdef __cplusplus
}
#endif
