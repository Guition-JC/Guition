#include "desktop_app.h"
#include "app_touch_view.h"

static void request_close(void *context)
{
    const desktop_app_host_t *host = context;
    host->request_close();
}

static bool open_app(const desktop_app_host_t *host)
{
    if (app_touch_view_build(host->body, host->width, host->height, request_close, (void *)host)) {
        return true;
    }
    host->show_toast(desktop_language_lookup(DESKTOP_TEXT_MUSIC_UNAVAILABLE));
    return false;
}

DESKTOP_APP_ICON_DECLARE(img_touch);

DESKTOP_APP_REGISTER(touch) = {
    .key = "touch",
    .title_key = DESKTOP_TEXT_APP_TOUCH,
    .caption_key = DESKTOP_TEXT_APP_TOUCH,
    .icon_key = DESKTOP_TEXT_APP_TOUCH,
    .subtitle_key = DESKTOP_TEXT_TOUCH_DRAWING_SUBTITLE,
    .icon = DESKTOP_APP_ICON(img_touch),
    .color_hex = 0x7C63D8,
    .canvas_hex = 0xDCE8F5,
    .order = 0,
    .use_own_exit_gesture = true,
    .open = open_app,
    .close = app_touch_view_cleanup,
};
