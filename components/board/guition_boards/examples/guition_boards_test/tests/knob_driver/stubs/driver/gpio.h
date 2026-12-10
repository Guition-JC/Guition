#pragma once
#include <stdint.h>
#include "esp_err.h"
typedef int gpio_num_t;
typedef int gpio_int_type_t;
typedef void (*gpio_isr_t)(void *);
#define GPIO_INTR_LOW_LEVEL 0
#define GPIO_INTR_HIGH_LEVEL 1
static inline esp_err_t gpio_intr_disable(gpio_num_t p) { (void)p; return ESP_OK; }
static inline esp_err_t gpio_isr_handler_remove(gpio_num_t p) { (void)p; return ESP_OK; }
int gpio_get_level(gpio_num_t pin);
