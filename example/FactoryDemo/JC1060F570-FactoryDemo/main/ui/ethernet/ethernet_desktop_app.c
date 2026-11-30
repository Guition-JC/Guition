#include "desktop_app.h"
#include "board_capabilities.h"
#include "app_ethernet_view.h"

#if FACTORY_BOARD_HAS_ETHERNET && CONFIG_ETHERNET_PHY_IP101
#define ETHERNET_SHORTCUT_VISIBLE true
#else
#define ETHERNET_SHORTCUT_VISIBLE false
#endif

static bool open_app(const desktop_app_host_t *host)
{
    app_ethernet_view_build(host->body, host->show_toast);
    return true;
}

DESKTOP_APP_ICON_DECLARE(img_ethernet);

DESKTOP_APP_REGISTER(ethernet) = {
    .key = "ethernet",
    .title_key = DESKTOP_TEXT_APP_ETHERNET,
    .caption_key = DESKTOP_TEXT_APP_ETHERNET,
    .icon_key = DESKTOP_TEXT_SERIAL_NETWORK_BUTTON,
    .subtitle_key = DESKTOP_TEXT_ETHERNET_SUBTITLE,
    .icon = DESKTOP_APP_ICON(img_ethernet),
    .color_hex = 0x3F7AB8,
    .canvas_hex = 0xDCE8F5,
    .order = 3,
    .hidden = !ETHERNET_SHORTCUT_VISIBLE,
    .open = open_app,
    .close = app_ethernet_view_cleanup,
};
