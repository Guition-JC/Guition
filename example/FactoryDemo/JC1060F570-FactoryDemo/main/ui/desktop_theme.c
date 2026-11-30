#include "desktop_theme.h"

#include <stdatomic.h>
#include <stdint.h>

#include "esp_log.h"
#include "nvs.h"

static const char s_namespace[] = "desktop_ui";
static const char s_key[] = "theme";
static atomic_uchar s_theme = DESKTOP_THEME_DEFAULT;

static bool theme_is_valid(desktop_theme_t theme)
{
    return theme == DESKTOP_THEME_DEFAULT || theme == DESKTOP_THEME_TECH_STYLE;
}

void desktop_theme_init(void)
{
    uint8_t theme = DESKTOP_THEME_DEFAULT;
    nvs_handle_t handle;
    esp_err_t result = nvs_open(s_namespace, NVS_READONLY, &handle);
    if (result == ESP_OK) {
        result = nvs_get_u8(handle, s_key, &theme);
        nvs_close(handle);
    }
    atomic_store(&s_theme, result == ESP_OK && theme_is_valid(theme) ? theme : DESKTOP_THEME_DEFAULT);
    if (result != ESP_OK && result != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGW("desktop_theme", "Unable to load theme: %s", esp_err_to_name(result));
    }
}

desktop_theme_t desktop_theme_get(void)
{
    return (desktop_theme_t)atomic_load(&s_theme);
}

esp_err_t desktop_theme_select(desktop_theme_t theme)
{
    if (!theme_is_valid(theme)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (theme == desktop_theme_get()) {
        return ESP_OK;
    }

    nvs_handle_t handle;
    esp_err_t result = nvs_open(s_namespace, NVS_READWRITE, &handle);
    if (result != ESP_OK) {
        return result;
    }
    result = nvs_set_u8(handle, s_key, (uint8_t)theme);
    if (result == ESP_OK) {
        result = nvs_commit(handle);
    }
    nvs_close(handle);
    if (result == ESP_OK) {
        atomic_store(&s_theme, (uint8_t)theme);
    }
    return result;
}
