/**
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include "battery_display_prefs.h"

#include "nvs.h"

static const char s_namespace[] = "battery_ui";
static const char s_fields_key[] = "fields";
static uint8_t s_fields = BATTERY_DISPLAY_CHARGE_ICON | BATTERY_DISPLAY_PERCENT;
static bool s_loaded;

static esp_err_t load_fields(void)
{
    if (s_loaded) {
        return ESP_OK;
    }
    nvs_handle_t handle;
    esp_err_t ret = nvs_open(s_namespace, NVS_READONLY, &handle);
    if (ret == ESP_OK) {
        uint8_t fields;
        ret = nvs_get_u8(handle, s_fields_key, &fields);
        if (ret == ESP_OK) {
            s_fields = fields;
        }
        nvs_close(handle);
    }
    s_loaded = ret == ESP_OK || ret == ESP_ERR_NVS_NOT_FOUND;
    return s_loaded ? ESP_OK : ret;
}

bool battery_display_show_icon(void)
{
    (void)load_fields();
    return (s_fields & BATTERY_DISPLAY_CHARGE_ICON) != 0;
}

bool battery_display_show_percent(void)
{
    (void)load_fields();
    return (s_fields & BATTERY_DISPLAY_PERCENT) != 0;
}

esp_err_t battery_display_set_visible(battery_display_field_t field, bool visible)
{
    if (field != BATTERY_DISPLAY_CHARGE_ICON && field != BATTERY_DISPLAY_PERCENT) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t ret = load_fields();
    if (ret != ESP_OK) {
        return ret;
    }
    const uint8_t fields = visible ? (s_fields | field) : (s_fields & ~field);
    if (fields == s_fields) {
        return ESP_OK;
    }
    nvs_handle_t handle;
    ret = nvs_open(s_namespace, NVS_READWRITE, &handle);
    if (ret != ESP_OK) {
        return ret;
    }
    ret = nvs_set_u8(handle, s_fields_key, fields);
    if (ret == ESP_OK) {
        ret = nvs_commit(handle);
    }
    nvs_close(handle);
    if (ret == ESP_OK) {
        s_fields = fields;
    }
    return ret;
}
