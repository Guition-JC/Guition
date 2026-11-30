#include "desktop_app.h"
#include "app_clock_view.h"

static bool open_app(const desktop_app_host_t *host)
{
    app_clock_view_build(host->body, host->show_toast);
    return true;
}

DESKTOP_APP_ICON_DECLARE(img_clock);

DESKTOP_APP_REGISTER(clock) = {
    .key = "clock",
    .title_key = DESKTOP_TEXT_FULLSCREEN_CLOCK,
    .caption_key = DESKTOP_TEXT_FULLSCREEN_CLOCK,
    .icon_key = DESKTOP_TEXT_FULLSCREEN_CLOCK,
    .subtitle_key = DESKTOP_TEXT_CLOCK_SUBTITLE,
    .icon = DESKTOP_APP_ICON(img_clock),
    .color_hex = 0x147EFB,
    .canvas_hex = 0x0E1420,
    .order = 10,
    .full_bleed = true,
    .open = open_app,
    .close = app_clock_view_destroy,
};
