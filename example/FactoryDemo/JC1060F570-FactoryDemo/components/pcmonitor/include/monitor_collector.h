#pragma once
#include "esp_err.h"
#include "monitor_ui.h"

/* ESP_ERR_INVALID_STATE means another session still owns the collector. */
esp_err_t monitor_collector_start(void);
/* Request cooperative shutdown and poll completion on the LVGL thread. */
bool monitor_collector_prepare_close(void);
/* Release storage after shutdown and after the UI stops borrowing snapshots. */
void monitor_collector_release(void);
/* Call after the view is destroyed. Releases buffers on the LVGL task when the worker exits. */
void monitor_collector_close_deferred(void);
esp_err_t monitor_collector_configure(const char *base_url,
                                      const char *username,
                                      const char *password);
void monitor_collector_pause(bool paused);
/* LVGL thread only. Returns NULL for unchanged data unless force is set.
 * Borrowed storage lasts until the next snapshot/presentation or release. */
const MonitorSnapshot *monitor_collector_snapshot(bool force);
bool monitor_collector_present(MonitorUi *ui);
/* Same LVGL-thread/lock requirement; use when returning from sample preview. */
bool monitor_collector_present_force(MonitorUi *ui);
/* Copies a non-sensitive diagnostic. */
void monitor_collector_status(char *text, size_t capacity);
