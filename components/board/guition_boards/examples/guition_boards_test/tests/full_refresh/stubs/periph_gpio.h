#pragma once
typedef struct { int gpio_num; } periph_gpio_handle_t;
int gpio_get_level(int gpio_num);
