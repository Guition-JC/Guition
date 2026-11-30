#pragma once

#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Create the spectrum view and start its private GMF microphone pipeline.
 * @param parent Parent object for the spectrum view.
 * @return ESP_OK on success, otherwise a pipeline or initialization error.
 */
esp_err_t spectrum_app_start(lv_obj_t *parent);

/** Start or poll release of the private pipeline and input ownership. */
bool spectrum_app_prepare_close(void);

/** Delete the view after spectrum_app_prepare_close reports completion. */
void spectrum_app_close(void);

#ifdef __cplusplus
}
#endif
