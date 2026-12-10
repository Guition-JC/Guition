#include "desktop_app.h"
#include "app_photo_view.h"
#include "esp_log.h"

static bool open_app(const desktop_app_host_t *host)
{
    if (app_photo_view_build(host->body, host->show_toast)) {
        return true;
    }
    ESP_LOGE("PhotoAlbum", "Album startup failed");
    host->show_toast(desktop_language_lookup(DESKTOP_TEXT_ALBUM_EMPTY));
    return false;
}

DESKTOP_APP_ICON_DECLARE(img_picture);

DESKTOP_APP_REGISTER(album) = {
    .key = "album",
    .title_key = DESKTOP_TEXT_APP_ALBUM,
    .caption_key = DESKTOP_TEXT_APP_ALBUM,
    .icon_key = DESKTOP_TEXT_APP_ALBUM,
    .subtitle_key = DESKTOP_TEXT_ALBUM_SUBTITLE,
    .icon = DESKTOP_APP_ICON(img_picture),
    .color_hex = 0x2D7DD2,
    .canvas_hex = 0x000000,
    .order = 13,
    .full_bleed = true,
    .open = open_app,
    .prepare_close = app_photo_view_prepare_close,
    .close = app_photo_view_cleanup,
};
