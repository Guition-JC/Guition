#include "desktop_app.h"
#include "i2ctools_view.h"

static bool open_app(const desktop_app_host_t *host)
{
    i2ctools_view_build(host->body, host->frame);
    return true;
}

DESKTOP_APP_ICON_DECLARE(img_i2ctools);

DESKTOP_APP_REGISTER(i2ctools) = {
    .key = "i2ctools",
    .title_key = DESKTOP_TEXT_APP_I2CTOOLS,
    .caption_key = DESKTOP_TEXT_I2CTOOLS_ICON,
    .icon_key = DESKTOP_TEXT_I2CTOOLS_ICON,
    .subtitle_key = DESKTOP_TEXT_I2CTOOLS_SUBTITLE,
    .icon = DESKTOP_APP_ICON(img_i2ctools),
    .color_hex = 0x0B4F6C,
    .canvas_hex = 0xDCE8F5,
    .order = 9,
    .open = open_app,
    .prepare_close = i2ctools_view_prepare_close,
    .close = i2ctools_view_cleanup,
};
