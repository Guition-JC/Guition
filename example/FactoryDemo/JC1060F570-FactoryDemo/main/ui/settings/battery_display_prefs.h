/**
 * SPDX-License-Identifier: GPL-2.0-only
 */
#pragma once

#include <stdbool.h>
#include "esp_err.h"

/* The settings view and status bar access these preferences under the LVGL lock. */
typedef enum {
    BATTERY_DISPLAY_CHARGE_ICON = 1,
    BATTERY_DISPLAY_PERCENT = 2,
} battery_display_field_t;

bool battery_display_show_icon(void);
bool battery_display_show_percent(void);
esp_err_t battery_display_set_visible(battery_display_field_t field, bool visible);
