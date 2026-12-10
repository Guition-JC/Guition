#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdatomic.h>
#include "esp_err.h"

bool test_audio_has_output(void);
bool test_audio_has_input(void);

/* Call from one worker at a time; SPIFFS must already be mounted at /audio. */
esp_err_t test_audio_run(bool record, const atomic_bool *cancel,
                         char *detail, size_t detail_size);
