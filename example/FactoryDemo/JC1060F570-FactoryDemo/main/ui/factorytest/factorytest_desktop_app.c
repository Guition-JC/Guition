#include "desktop_app.h"
#include "app_factory_test_view.h"
#include "desktop_theme.h"

static void cover_changed(bool covered, void *context)
{
    const desktop_app_host_t *host = context;
    host->set_exit_strip_covered(covered);
}

static bool open_app(const desktop_app_host_t *host)
{
    app_factory_test_view_build(host->body, host->show_toast, cover_changed, (void *)host);
    return true;
}

DESKTOP_APP_ICON_DECLARE(img_test);

DESKTOP_APP_REGISTER(factorytest) = {
    .key = "factorytest",
    .title_key = DESKTOP_TEXT_APP_FACTORY_TEST,
    .caption_key = DESKTOP_TEXT_APP_FACTORY_TEST,
    .icon_key = DESKTOP_TEXT_APP_FACTORY_TEST,
    .icon = DESKTOP_APP_ICON(img_test),
    .color_hex = 0x1F7A6B,
    DESKTOP_APP_THEMED_CANVAS(0xDCE8F5, MONITOR_SCREEN),
    .order = 14,
    .open = open_app,
    .close = app_factory_test_view_cleanup,
};
