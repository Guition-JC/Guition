#include "sdkconfig.h"
#include "theme_images.h"

#if CONFIG_ESP_BOARD_JC8048F550 || CONFIG_ESP_BOARD_JC8048F543
#define ICON_SIZE 82
#else
#define ICON_SIZE 112
#endif

extern const uint8_t _binary_tech_desktop_icons_bin_start[];

/* The icon planes are stored in filename order. */
#define DESKTOP_ICON(name, index)                                          \
    THEME_IMAGE(tech_##name, ICON_SIZE, ICON_SIZE,                           \
                _binary_tech_desktop_icons_bin_start +                      \
                    (index) * THEME_IMAGE_BYTES(ICON_SIZE, ICON_SIZE))

DESKTOP_ICON(image_serial, 0);
DESKTOP_ICON(image_video, 1);
DESKTOP_ICON(img_aichat, 2);
DESKTOP_ICON(img_calculator, 3);
DESKTOP_ICON(img_clock, 4);
DESKTOP_ICON(img_ethernet, 5);
DESKTOP_ICON(img_gpio, 6);
DESKTOP_ICON(img_i2ctools, 7);
DESKTOP_ICON(img_music, 8);
DESKTOP_ICON(img_pcmonitor, 9);
DESKTOP_ICON(img_picture, 10);
DESKTOP_ICON(img_setting, 11);
DESKTOP_ICON(img_spectrum, 12);
DESKTOP_ICON(img_test, 13);
DESKTOP_ICON(img_touch, 14);
DESKTOP_ICON(img_usbstick, 15);
DESKTOP_ICON(img_wifi, 16);
