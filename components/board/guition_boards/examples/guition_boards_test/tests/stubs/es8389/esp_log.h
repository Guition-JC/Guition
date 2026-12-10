#pragma once
#define ESP_LOGE(tag, ...) ((void)(tag))
#define ESP_LOGW(tag, ...) ((void)(tag))
#define ESP_LOGI(tag, ...) ((void)(tag))
#define ESP_LOGD(tag, ...) ((void)(tag))
#include <stddef.h>
#define LOG_LOCAL_LEVEL 0
#define ESP_LOG_INFO 3
#define esp_log_write(...) ((void)0)
