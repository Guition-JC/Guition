#include "desktop_app.h"
#include "board_capabilities.h"
#include "app_gpio_view.h"

#if FACTORY_BOARD_HAS_ETHERNET && CONFIG_ETHERNET_PHY_IP101
#define ETHERNET_SHORTCUT_VISIBLE true
#else
#define ETHERNET_SHORTCUT_VISIBLE false
#endif

static bool open_app(const desktop_app_host_t *host)
{
    app_gpio_view_build(host->body, host->show_toast);
    return true;
}

DESKTOP_APP_ICON_DECLARE(img_gpio);

DESKTOP_APP_REGISTER(gpio) = {
    .key = "gpio",
    .title_key = DESKTOP_TEXT_APP_GPIO,
    .caption_key = DESKTOP_TEXT_APP_GPIO,
    .icon_key = DESKTOP_TEXT_APP_GPIO,
    .subtitle_key = DESKTOP_TEXT_GPIO_SUBTITLE,
    .icon = DESKTOP_APP_ICON(img_gpio),
    .color_hex = 0x2B9D91,
    .canvas_hex = 0xDCE8F5,
    .order = 3,
    .hidden = ETHERNET_SHORTCUT_VISIBLE,
    .open = open_app,
    .close = app_gpio_view_cleanup,
};
