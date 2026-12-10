#pragma once
typedef struct {
    const char *sub_type;
    union { struct { const char *gpio_name; } gpio; } sub_cfg;
} dev_button_config_t;
