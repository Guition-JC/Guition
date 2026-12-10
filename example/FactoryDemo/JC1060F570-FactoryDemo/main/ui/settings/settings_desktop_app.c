#include "desktop_app.h"
#include "app_settings_view.h"

static bool open_app(const desktop_app_host_t *host)
{
    app_settings_view_build(host->body, host->show_toast, host->change_language,
                            host->change_font, host->change_theme);
    return true;
}

DESKTOP_APP_ICON_DECLARE(img_setting);

DESKTOP_APP_REGISTER(settings) = {
    .key = "settings",
    .title_key = DESKTOP_TEXT_APP_SETTINGS,
    .caption_key = DESKTOP_TEXT_APP_SETTINGS,
    .icon_key = DESKTOP_TEXT_APP_SETTINGS,
    .icon = DESKTOP_APP_ICON(img_setting),
    .color_hex = 0x687C93,
    DESKTOP_APP_THEMED_CANVAS(0xDCE8F5, MONITOR_SCREEN),
    .order = 1,
    .open = open_app,
    .prepare_close = app_settings_view_prepare_close,
    .close = app_settings_view_destroy,
};
