#include "desktop_app.h"
#include "spectrum_app.h"
#include "esp_log.h"

static bool open_app(const desktop_app_host_t *host)
{
    const esp_err_t result = spectrum_app_start(host->body);
    if (result != ESP_OK) {
        ESP_LOGE("SpectrumUI", "Spectrum startup failed: %s", esp_err_to_name(result));
        host->show_toast(desktop_language_lookup(DESKTOP_TEXT_MUSIC_UNAVAILABLE));
    }
    return true;
}

DESKTOP_APP_ICON_DECLARE(img_spectrum);

DESKTOP_APP_REGISTER(spectrum) = {
    .key = "spectrum",
    .title_key = DESKTOP_TEXT_APP_SPECTRUM,
    .caption_key = DESKTOP_TEXT_APP_SPECTRUM,
    .icon_key = DESKTOP_TEXT_APP_SPECTRUM,
    .subtitle_key = DESKTOP_TEXT_SPECTRUM_SUBTITLE,
    .icon = DESKTOP_APP_ICON(img_spectrum),
    .color_hex = 0x2C9DFF,
    .canvas_hex = 0x000000,
    .order = 12,
    .full_bleed = true,
    .open = open_app,
    .prepare_close = spectrum_app_prepare_close,
    .close = spectrum_app_close,
};
