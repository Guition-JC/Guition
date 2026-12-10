#include "desktop_app.h"
#include "desktop_app_close_work.h"
#include "app_video_player_view.h"
#include "video_player_service.h"
#include "music_player_service.h"

static desktop_app_close_work_t s_video_close_work;
static atomic_bool s_starting;
static esp_err_t s_music_result;
static esp_err_t s_video_result;

static void start_video_service(void *context)
{
    (void)context;
    s_music_result = music_player_service_return_home();
    s_video_result = video_player_service_enter();
    atomic_store_explicit(&s_starting, false, memory_order_release);
    vTaskDelete(NULL);
}

/* Called by the view on the LVGL task until the catalog is available. */
static bool poll_startup(app_video_player_view_toast_cb_t toast)
{
    if (atomic_load_explicit(&s_starting, memory_order_acquire)) {
        return false;
    }
    if (toast != NULL && s_music_result != ESP_OK && s_music_result != ESP_ERR_INVALID_STATE) {
        toast(desktop_language_lookup(DESKTOP_TEXT_MUSIC_UNAVAILABLE));
    }
    if (toast != NULL && s_video_result != ESP_OK && s_video_result != ESP_ERR_NOT_FOUND) {
        toast(desktop_language_lookup(s_video_result == ESP_ERR_NO_MEM ?
                                     DESKTOP_TEXT_VIDEO_NO_MEMORY : DESKTOP_TEXT_VIDEO_ERROR));
    }
    return true;
}

static void stop_video_service(void *context)
{
    (void)context;
    (void)video_player_service_exit();
}

static bool prepare_video_close(void)
{
    if (atomic_load_explicit(&s_starting, memory_order_acquire)) {
        return false;
    }
    return desktop_app_close_work_poll(&s_video_close_work, stop_video_service, NULL) &&
           !video_player_service_is_entered();
}

static bool open_app(const desktop_app_host_t *host)
{
    atomic_store_explicit(&s_starting, true, memory_order_relaxed);
    if (!app_video_player_view_build(host->body, host->show_toast, poll_startup)) {
        atomic_store_explicit(&s_starting, false, memory_order_release);
        return false;
    }
    if (xTaskCreate(start_video_service, "video_open", 5120, NULL, tskIDLE_PRIORITY, NULL) != pdPASS) {
        s_music_result = ESP_OK;
        s_video_result = ESP_ERR_NO_MEM;
        atomic_store_explicit(&s_starting, false, memory_order_release);
    }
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
