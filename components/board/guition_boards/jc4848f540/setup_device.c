// SPDX-License-Identifier: MIT

#include "esp_board_manager.h"
#include "dev_display_lcd.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_st7102.h"
#include "esp_lcd_touch_st7102.h"

esp_err_t lcd_panel_factory_entry_t(esp_lcd_panel_io_handle_t io,
                                  const esp_lcd_panel_dev_config_t *config,
                                  esp_lcd_panel_handle_t *out)
{
    esp_err_t ret = ESP_ERR_INVALID_ARG;
    if (out) {
        *out = NULL;
    }
    if (!io || !config || !out) {
        goto release_io;
    }

    dev_display_lcd_config_t *board = NULL;
    ret = esp_board_manager_get_device_config("display_lcd", (void **)&board);
    if (ret != ESP_OK) {
        goto release_io;
    }
    if (!board) {
        ret = ESP_ERR_INVALID_STATE;
        goto release_io;
    }

    st7102_vendor_config_t vendor = {
        .rgb_config = &board->sub_cfg.rgb_3wire_spi.rgb_panel_config,
        .flags = {
            .auto_del_panel_io = true,
        },
    };
    esp_lcd_panel_dev_config_t panel = *config;
    panel.vendor_config = &vendor;
    /* ST7102 consumes the IO on every return path. It sends commands and
     * releases GPIO40/5/0 before creating the RGB panel on the shared GPIO5/0 pins. */
    return esp_lcd_new_panel_st7102(io, &panel, out);

release_io:
    /* Board Manager skips cleanup because auto_del_panel_io is set in YAML. */
    if (io) {
        esp_lcd_panel_io_del(io);
    }
    return ret;
}

esp_err_t lcd_touch_factory_entry_t(esp_lcd_panel_io_handle_t io,
                                  const esp_lcd_touch_config_t *config,
                                  esp_lcd_touch_handle_t *out)
{
    return esp_lcd_touch_new_i2c_st7102(io, config, out);
}
