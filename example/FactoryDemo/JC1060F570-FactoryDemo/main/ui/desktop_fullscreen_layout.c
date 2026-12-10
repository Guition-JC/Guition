#include "desktop_fullscreen_layout.h"

#include "desktop_theme.h"

#define DESKTOP_FULLSCREEN_SAFE_X_PERCENT 2
#define DESKTOP_FULLSCREEN_SAFE_TOP_PERCENT 3
#define DESKTOP_FULLSCREEN_SAFE_BOTTOM_PERCENT 2
#define DESKTOP_FULLSCREEN_HEADER_PERCENT 15
#define DESKTOP_FULLSCREEN_GAP 8

void desktop_fullscreen_layout_style_panel(lv_obj_t *object,
                                         lv_color_t background,
                                         int32_t radius)
{
    if (object == NULL) {
        return;
    }
    lv_obj_set_style_bg_color(object, background, 0);
    lv_obj_set_style_bg_opa(object, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(object, 0, 0);
    lv_obj_set_style_radius(object, radius, 0);
    lv_obj_set_style_pad_all(object, 0, 0);
    lv_obj_clear_flag(object, LV_OBJ_FLAG_SCROLLABLE);
}

bool desktop_fullscreen_layout_create(lv_obj_t *parent,
                                     lv_color_t canvas,
                                     const char *status,
                                     desktop_fullscreen_layout_t *layout)
{
    if (parent == NULL || layout == NULL) {
        return false;
    }
    *layout = (desktop_fullscreen_layout_t){.root = parent};
    desktop_fullscreen_layout_style_panel(parent, canvas, 0);
    lv_obj_set_size(parent, LV_PCT(100), LV_PCT(100));
    lv_obj_update_layout(parent);

    const int32_t width = lv_obj_get_width(parent);
    const int32_t height = lv_obj_get_height(parent);
    lv_obj_set_style_pad_left(parent, width * DESKTOP_FULLSCREEN_SAFE_X_PERCENT / 100, 0);
    lv_obj_set_style_pad_right(parent, width * DESKTOP_FULLSCREEN_SAFE_X_PERCENT / 100, 0);
    lv_obj_set_style_pad_top(parent, height * DESKTOP_FULLSCREEN_SAFE_TOP_PERCENT / 100, 0);
    lv_obj_set_style_pad_bottom(parent, height * DESKTOP_FULLSCREEN_SAFE_BOTTOM_PERCENT / 100, 0);
    lv_obj_set_style_pad_row(parent, DESKTOP_FULLSCREEN_GAP, 0);
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(parent, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);

    if (status != NULL) {
        lv_obj_t *header = lv_obj_create(parent);
        desktop_fullscreen_layout_style_panel(header, canvas, 0);
        lv_obj_set_size(header, LV_PCT(100), LV_PCT(DESKTOP_FULLSCREEN_HEADER_PERCENT));
        layout->status = lv_label_create(header);
        lv_label_set_text(layout->status, status);
        lv_obj_set_width(layout->status, LV_PCT(100));
        lv_label_set_long_mode(layout->status, LV_LABEL_LONG_DOT);
        lv_obj_align(layout->status, LV_ALIGN_LEFT_MID, 0, 0);
    }

    layout->content = lv_obj_create(parent);
    desktop_fullscreen_layout_style_panel(layout->content, canvas, 0);
    lv_obj_set_width(layout->content, LV_PCT(100));
    lv_obj_set_flex_grow(layout->content, 1);
    lv_obj_set_style_pad_column(layout->content, DESKTOP_FULLSCREEN_GAP, 0);
    lv_obj_set_flex_flow(layout->content, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(layout->content, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    return true;
}

lv_obj_t *desktop_fullscreen_layout_create_panel(lv_obj_t *parent,
                                               lv_color_t background,
                                               int32_t width_percent,
                                               int32_t radius,
                                               lv_flex_flow_t flow)
{
    if (parent == NULL) {
        return NULL;
    }
    lv_obj_t *panel = lv_obj_create(parent);
    desktop_fullscreen_layout_style_panel(panel, background, radius);
    if (radius > 0) {
        desktop_theme_outline(panel, lv_color_hex(MONITOR_BORDER));
    }
    if (width_percent > 0) {
        lv_obj_set_width(panel, LV_PCT(width_percent));
    } else {
        lv_obj_set_flex_grow(panel, 1);
    }
    lv_obj_set_height(panel, LV_PCT(100));
    lv_obj_set_flex_flow(panel, flow);
    lv_obj_set_flex_align(panel, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    return panel;
}
