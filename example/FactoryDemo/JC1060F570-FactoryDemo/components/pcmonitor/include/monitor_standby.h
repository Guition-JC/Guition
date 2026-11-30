#pragma once

#include "lvgl.h"
#include <stdbool.h>

/* Call on the LVGL task, using the screen-sized standby overlay as parent. */
bool monitor_standby_open(lv_obj_t *parent, bool chinese, const lv_font_t *font);
void monitor_standby_refresh(void);
void monitor_standby_close(void);
