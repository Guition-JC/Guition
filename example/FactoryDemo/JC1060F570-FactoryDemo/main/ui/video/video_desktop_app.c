#include "desktop_app.h"
#include "desktop_app_close_work.h"
#include "app_video_player_view.h"
#include "video_player_service.h"
#include "music_player_service.h"

static desktop_app_close_work_t s_video_close_work;

static void stop_video_service(void *context)
{
    (void)context;
    (void)video_player_service_exit();
}

static bool prepare_video_close(void)
{
    return desktop_app_close_work_poll(&s_video_close_work, stop_video_service, NULL) &&
           !video_player_service_is_entered();
}

static bool open_app(const desktop_app_host_t *host)
{
    const esp_err_t music_result = music_player_service_return_home();
    if (music_result != ESP_OK && music_result != ESP_ERR_INVALID_STATE) {
        host->show_toast(desktop_language_lookup(DESKTOP_TEXT_MUSIC_UNAVAILABLE));
    }
    const esp_err_t video_result = video_player_service_enter();
    if (video_result != ESP_OK && video_result != ESP_ERR_NOT_FOUND) {
        host->show_toast(desktop_language_lookup(DESKTOP_TEXT_VIDEO_ERROR));
    }
    app_video_player_view_build(host->body, host->show_toast);
    return true;
}

DESKTOP_APP_ICON_DECLARE(image_video);

DESKTOP_APP_REGISTER(video) = {
    .key = "video",
    .title_key = DESKTOP_TEXT_APP_VIDEO_PLAYER,
    .caption_key = DESKTOP_TEXT_APP_VIDEO_PLAYER,
    .icon_key = DESKTOP_TEXT_APP_VIDEO_PLAYER,
    .subtitle_key = DESKTOP_TEXT_FULLSCREEN_VIDEO,
    .icon = DESKTOP_APP_ICON(image_video),
    .color_hex = 0xD84A6A,
    .canvas_hex = 0x000000,
    .order = 6,
    .full_bleed = true,
    .open = open_app,
    .prepare_close = prepare_video_close,
    .close = app_video_player_view_cleanup,
};
