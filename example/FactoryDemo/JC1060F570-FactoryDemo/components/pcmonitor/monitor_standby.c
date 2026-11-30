#include "monitor_standby.h"

#include <string.h>

#include "esp_log.h"
#include "monitor_collector.h"
#include "pcmonitor_service.h"

static MonitorUi *s_overview;
static bool s_start_pending;
static bool s_owns_collector;

static void start_saved_collector(void)
{
    pcmonitor_config_t config;
    if (!pcmonitor_service_read_saved_config(&config)) {
        s_start_pending = false;
        return;
    }

    esp_err_t result = monitor_collector_start();
    if (result == ESP_OK) {
        result = monitor_collector_configure(config.base_url, config.username, config.password);
        if (result == ESP_OK) {
            s_owns_collector = true;
        } else {
            monitor_collector_close_deferred();
        }
    }
    memset(&config, 0, sizeof(config));
    s_start_pending = result == ESP_ERR_INVALID_STATE;
    if (result != ESP_OK && !s_start_pending) {
        ESP_LOGW("MonitorStandby", "Unable to start monitor: %s", esp_err_to_name(result));
    }
}

bool monitor_standby_open(lv_obj_t *parent, bool chinese, const lv_font_t *font)
{
    s_overview = monitor_ui_create_standby(parent, chinese, font);
    if (!s_overview) {
        return false;
    }
    s_start_pending = true;
    monitor_standby_refresh();
    return true;
}

void monitor_standby_refresh(void)
{
    if (!s_overview) {
        return;
    }
    const bool online = pcmonitor_service_station_ready();
    if (s_start_pending && online) {
        start_saved_collector();
    }
    if (s_owns_collector) {
        monitor_collector_pause(!online);
        monitor_collector_present(s_overview);
    }
}

void monitor_standby_close(void)
{
    if (s_overview) {
        monitor_ui_destroy(s_overview);
        s_overview = NULL;
    }
    if (s_owns_collector) {
        monitor_collector_close_deferred();
        s_owns_collector = false;
    }
    s_start_pending = false;
}
