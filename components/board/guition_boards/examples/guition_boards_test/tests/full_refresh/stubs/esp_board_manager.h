#pragma once
#ifndef TEST_BOARD_NAME
#define TEST_BOARD_NAME "host board"
#endif
static const struct { const char *name; } g_esp_board_info = {TEST_BOARD_NAME};
static inline void esp_board_manager_print_board_info(void) {}
#include <stdbool.h>
#include "esp_err.h"
esp_err_t esp_board_manager_get_device_config(const char *name, void **config);
esp_err_t esp_board_manager_get_device_handle(const char *name, void **handle);
esp_err_t esp_board_manager_init_device_by_name(const char *name);
esp_err_t esp_board_manager_get_periph_handle(const char *name, void **handle);
bool esp_board_manager_check_name(const char *name);
