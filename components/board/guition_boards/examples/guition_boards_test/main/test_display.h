#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

typedef struct {
    int x;
    int y;
} test_touch_point_t;

/* A touch initialization failure leaves the LCD available and returns ESP_OK. */
esp_err_t test_display_init(void);
bool test_display_has_touch(void);
bool test_display_touch_ready(void);
int test_display_width(void);
int test_display_height(void);
bool test_display_lock(int timeout_ms);
void test_display_unlock(void);

/* Copy the latest adapter sample; this never reads the touch controller. */
void test_display_read_points(test_touch_point_t *points, size_t capacity, size_t *count);
