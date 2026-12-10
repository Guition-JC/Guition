#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

/* Call lifecycle and read/write functions from the UI task only. */
bool test_strip_supported(void);
esp_err_t test_strip_start(void);
/* Native HSV units: hue 0..359, saturation/value 0..255. */
esp_err_t test_strip_set_hsv(uint16_t hue, uint8_t saturation, uint8_t value);
esp_err_t test_strip_stop(void);
bool test_knob_supported(void);
esp_err_t test_knob_start(void);
/* Count is relative to start; direction is the last event: -1 left, +1 right, 0 none. */
void test_knob_read(int *count, int *direction);
esp_err_t test_knob_stop(void);
