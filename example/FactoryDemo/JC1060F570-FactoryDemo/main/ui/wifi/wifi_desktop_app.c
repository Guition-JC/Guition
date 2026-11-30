#include "desktop_app.h"
#include "app_wifi_view.h"
#include "app_wifi_widgets.h"

static bool open_app(const desktop_app_host_t *host)
{
    app_wifi_view_build(host->body, host->show_toast);
    return true;
}

DESKTOP_APP_ICON_DECLARE(img_wifi);

DESKTOP_APP_REGISTER(wifi) = {
    .key = "wifi",
    .title_key = DESKTOP_TEXT_APP_WIFI,
    .caption_key = DESKTOP_TEXT_APP_WIFI,
    .icon_key = DESKTOP_TEXT_APP_WIFI,
    .subtitle_key = DESKTOP_TEXT_WIFI_SUBTITLE,
    .icon = DESKTOP_APP_ICON(img_wifi),
    .color_hex = 0x2F96D2,
    DESKTOP_APP_THEMED_CANVAS(APP_WIFI_DEFAULT_CANVAS_HEX, APP_WIFI_TECH_CANVAS_HEX),
    .order = 2,
    .open = open_app,
    .close = app_wifi_view_cleanup,
};
