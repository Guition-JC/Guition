#pragma once
#include <stdint.h>
#include "esp_err.h"
typedef void *led_strip_handle_t;
typedef struct { led_strip_handle_t strip_handle; } dev_led_strip_handles_t;
typedef struct { struct {uint32_t max_leds;} strip_config; } dev_led_strip_config_t;
esp_err_t led_strip_clear(led_strip_handle_t);
esp_err_t led_strip_refresh(led_strip_handle_t);
esp_err_t led_strip_set_pixel_hsv(led_strip_handle_t,uint32_t,uint16_t,uint8_t,uint8_t);
