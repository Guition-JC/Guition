#pragma once
#include <stddef.h>
#include <stdatomic.h>
#include "esp_err.h"
#include "test_model.h"
esp_err_t test_storage_mount_audio(void);
esp_err_t test_storage_sd(char names[TEST_DIRECTORY_LIMIT][TEST_NAME_SIZE], size_t *count,
                          const atomic_bool *cancel, char *detail, size_t size);
