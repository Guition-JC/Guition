#include "desktop_app.h"
#include "app_serial_ui.h"

static bool open_app(const desktop_app_host_t *host)
{
    app_serial_ui_build(host->body, host->frame, host->show_toast);
    return true;
}

DESKTOP_APP_ICON_DECLARE(image_serial);

DESKTOP_APP_REGISTER(serial) = {
    .key = "serial",
    .title_key = DESKTOP_TEXT_APP_SERIAL,
    .caption_key = DESKTOP_TEXT_APP_SERIAL,
    .icon_key = DESKTOP_TEXT_APP_SERIAL,
    .subtitle_key = DESKTOP_TEXT_SERIAL_SUBTITLE,
    .icon = DESKTOP_APP_ICON(image_serial),
    .color_hex = 0x65768D,
    .canvas_hex = 0xDCE8F5,
    .order = 7,
    .open = open_app,
    .close = app_serial_ui_destroy,
};
