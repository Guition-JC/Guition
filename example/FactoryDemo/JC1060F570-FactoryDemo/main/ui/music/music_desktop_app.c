#include "desktop_app.h"
#include "desktop_app_close_work.h"
#include "app_music_view.h"
#include "music_player_service.h"

static desktop_app_close_work_t s_music_close_work;
static esp_err_t s_music_close_result;

static void stop_music_service(void *context)
{
    (void)context;
    s_music_close_result = music_player_service_return_home();
}

static bool prepare_music_close(void)
{
    if (!app_music_view_prepare_close()) {
        return false;
    }
    if (!desktop_app_close_work_poll(&s_music_close_work, stop_music_service, NULL)) {
        return false;
    }
    return s_music_close_result == ESP_OK || s_music_close_result == ESP_ERR_INVALID_STATE;
}

static bool open_app(const desktop_app_host_t *host)
{
    if (music_player_service_enter() != ESP_OK) {
        host->show_toast(desktop_language_lookup(DESKTOP_TEXT_MUSIC_UNAVAILABLE));
    }
    app_music_view_build(host->body, host->show_toast);
    return true;
}

DESKTOP_APP_ICON_DECLARE(img_music);

DESKTOP_APP_REGISTER(music) = {
    .key = "music",
    .title_key = DESKTOP_TEXT_APP_MUSIC,
    .caption_key = DESKTOP_TEXT_APP_MUSIC,
    .icon_key = DESKTOP_TEXT_APP_MUSIC,
    .subtitle_key = DESKTOP_TEXT_FULLSCREEN_MUSIC,
    .icon = DESKTOP_APP_ICON(img_music),
    .color_hex = 0xB05AC5,
    .canvas_hex = 0x000000,
    .order = 5,
    .open = open_app,
    .prepare_close = prepare_music_close,
    .close = app_music_view_cleanup,
};
