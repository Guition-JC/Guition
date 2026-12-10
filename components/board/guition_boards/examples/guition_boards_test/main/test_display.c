#include <string.h>
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "esp_log.h"
#include "esp_board_manager.h"
#include "dev_display_lcd.h"
#if CONFIG_ESP_BOARD_DEV_LCD_TOUCH_SUPPORT && !CONFIG_GUITION_TOUCH_NONE
#include "dev_lcd_touch.h"
#endif
#include "esp_lv_adapter.h"
#include "test_display.h"
#if CONFIG_ESP_BOARD_JC3248W535
#include "test_display_full_refresh.h"
#endif

static const char *TAG = "test_display";
static lv_display_t *s_display;
static bool s_touch_ready;
static int s_width;
static int s_height;
#if CONFIG_ESP_BOARD_DEV_LCD_TOUCH_SUPPORT && !CONFIG_GUITION_TOUCH_NONE
static portMUX_TYPE s_points_lock = portMUX_INITIALIZER_UNLOCKED;
static test_touch_point_t s_points[CONFIG_ESP_LCD_TOUCH_MAX_POINTS];
static size_t s_point_count;
#endif

static const char *touch_device_name(void)
{
#if !CONFIG_ESP_BOARD_DEV_LCD_TOUCH_SUPPORT || CONFIG_GUITION_TOUCH_NONE
    return NULL;
#elif CONFIG_GUITION_TOUCH_RESISTIVE
    return esp_board_manager_check_name("lcd_touch_resistive") ? "lcd_touch_resistive" : NULL;
#else
    return esp_board_manager_check_name("lcd_touch") ? "lcd_touch" : NULL;
#endif
}

#if CONFIG_ESP_BOARD_DEV_LCD_TOUCH_SUPPORT && !CONFIG_GUITION_TOUCH_NONE
static esp_err_t read_touch(esp_lcd_touch_handle_t handle,
                            esp_lcd_touch_point_data_t *points, uint8_t *count,
                            uint8_t capacity, void *context)
{
    (void)context;
    esp_lcd_touch_point_data_t sample[CONFIG_ESP_LCD_TOUCH_MAX_POINTS] = {0};
    uint8_t sample_count = 0;
    *count = 0;
    esp_err_t ret = esp_lcd_touch_read_data(handle);
    if (ret == ESP_OK) {
        ret = esp_lcd_touch_get_data(handle, sample, &sample_count,
                                     CONFIG_ESP_LCD_TOUCH_MAX_POINTS);
    }
    if (ret != ESP_OK) {
        sample_count = 0;
    }

    /* Only this callback consumes the driver sample. The UI reads a copy. */
    portENTER_CRITICAL(&s_points_lock);
    s_point_count = sample_count;
    for (uint8_t i = 0; i < sample_count; ++i) {
        s_points[i].x = sample[i].x;
        s_points[i].y = sample[i].y;
    }
    portEXIT_CRITICAL(&s_points_lock);

    /* A single menu pointer avoids simultaneous clicks from multiple fingers. */
    if (sample_count && capacity) {
        points[0] = sample[0];
        *count = 1;
    }
    return ret;
}

static esp_err_t register_touch(const char *name)
{
    esp_err_t ret = esp_board_manager_init_device_by_name(name);
    if (ret != ESP_OK) {
        return ret;
    }
    /* The resistive custom device exposes this same handle as its first member. */
    dev_lcd_touch_handles_t *device = NULL;
    ret = esp_board_manager_get_device_handle(name, (void **)&device);
    if (ret == ESP_OK && device && device->touch_handle) {
        esp_lv_adapter_touch_config_t config = {
            .disp = s_display,
            .handle = device->touch_handle,
            .scale = {.x = 1.0f, .y = 1.0f},
            .multi_touch = {.mode = ESP_LV_ADAPTER_TOUCH_MODE_SINGLE, .pointers = 1},
            .callbacks = {.custom_touch_read = read_touch},
        };
        if (esp_lv_adapter_register_touch(&config)) {
            s_touch_ready = true;
            return ESP_OK;
        }
        ret = ESP_ERR_NO_MEM;
    } else if (ret == ESP_OK) {
        ret = ESP_ERR_INVALID_STATE;
    }
    esp_err_t cleanup = esp_board_manager_deinit_device_by_name(name);
    if (cleanup != ESP_OK) {
        ESP_LOGW(TAG, "Touch cleanup: %s", esp_err_to_name(cleanup));
    }
    return ret;
}
#endif

esp_err_t test_display_init(void)
{
    if (s_display) {
        return ESP_ERR_INVALID_STATE;
    }
    bool adapter_ready = false;
    bool brightness_ready = false;
    const char *touch_name = touch_device_name();
    dev_display_lcd_handles_t *lcd = NULL;
    dev_display_lcd_config_t *lcd_config = NULL;
    esp_err_t ret = esp_board_manager_init_device_by_name("display_lcd");
    if (ret != ESP_OK) {
        return ret;
    }
    ret = esp_board_manager_get_device_handle("display_lcd", (void **)&lcd);
    if (ret != ESP_OK || !lcd || !lcd->panel_handle) {
        if (ret == ESP_OK) ret = ESP_ERR_INVALID_STATE;
        goto fail;
    }
    ret = esp_board_manager_get_device_config("display_lcd", (void **)&lcd_config);
    if (ret != ESP_OK || !lcd_config || !lcd_config->sub_type ||
        lcd_config->lcd_width <= 0 || lcd_config->lcd_height <= 0) {
        if (ret == ESP_OK) ret = ESP_ERR_INVALID_STATE;
        goto fail;
    }
    s_width = lcd_config->lcd_width;
    s_height = lcd_config->lcd_height;

    esp_lv_adapter_display_config_t display_config;
    if (strcmp(lcd_config->sub_type, ESP_BOARD_DEVICE_LCD_SUB_TYPE_DSI) == 0) {
        display_config = ESP_LV_ADAPTER_DISPLAY_MIPI_DEFAULT_CONFIG(
            lcd->panel_handle, lcd->io_handle, s_width, s_height, ESP_LV_ADAPTER_ROTATE_0);
    } else if (strcmp(lcd_config->sub_type, ESP_BOARD_DEVICE_LCD_SUB_TYPE_SPI) == 0) {
#if CONFIG_SPIRAM
        display_config = ESP_LV_ADAPTER_DISPLAY_SPI_WITH_PSRAM_DEFAULT_CONFIG(
            lcd->panel_handle, lcd->io_handle, s_width, s_height, ESP_LV_ADAPTER_ROTATE_0);
#else
        display_config = ESP_LV_ADAPTER_DISPLAY_SPI_WITHOUT_PSRAM_DEFAULT_CONFIG(
            lcd->panel_handle, lcd->io_handle, s_width, s_height, ESP_LV_ADAPTER_ROTATE_0);
#endif
    } else if (strncmp(lcd_config->sub_type, ESP_BOARD_DEVICE_LCD_SUB_TYPE_RGB, 3) == 0) {
        display_config = ESP_LV_ADAPTER_DISPLAY_RGB_DEFAULT_CONFIG(
            lcd->panel_handle, lcd->io_handle, s_width, s_height, ESP_LV_ADAPTER_ROTATE_0);
#if CONFIG_IDF_TARGET_ESP32S3
        display_config.tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_DOUBLE_DIRECT;
#endif
        display_config.profile.use_psram = true;
        display_config.profile.buffer_height = s_height;
    } else {
        ret = ESP_ERR_NOT_SUPPORTED;
        goto fail;
    }

#if CONFIG_ESP_BOARD_JC3248W535
    /* QSPI uses the normal adapter transfer path with screen-sized buffers. */
    display_config.profile.buffer_height = s_height;
    display_config.profile.use_psram = true;
    display_config.profile.require_double_buffer = true;
#endif

    esp_lv_adapter_config_t adapter_config = ESP_LV_ADAPTER_DEFAULT_CONFIG();
    adapter_config.stack_in_psram = false;
    ret = esp_lv_adapter_init(&adapter_config);
    if (ret != ESP_OK) goto fail;
    adapter_ready = true;
    s_display = esp_lv_adapter_register_display(&display_config);
    if (!s_display) {
        ret = ESP_ERR_NO_MEM;
        goto fail;
    }

#if CONFIG_ESP_BOARD_JC3248W535
    /* Even a small UI change must redraw and transmit the complete frame. */
    if (!test_display_enable_full_refresh(s_display)) {
        ret = ESP_ERR_INVALID_SIZE;
        goto fail;
    }
#endif

#if CONFIG_ESP_BOARD_DEV_LCD_TOUCH_SUPPORT && !CONFIG_GUITION_TOUCH_NONE
    if (touch_name) {
        esp_err_t touch_ret = register_touch(touch_name);
        if (touch_ret != ESP_OK) {
            ESP_LOGE(TAG, "Touch unavailable: %s", esp_err_to_name(touch_ret));
        }
    }
#endif
    if (esp_board_manager_check_name("lcd_brightness")) {
        ret = esp_board_manager_init_device_by_name("lcd_brightness");
        if (ret != ESP_OK) goto fail;
        brightness_ready = true;
    }
    ret = esp_lv_adapter_start();
    if (ret != ESP_OK) goto fail;
    return ESP_OK;

fail:
    ESP_LOGE(TAG, "LCD initialization: %s", esp_err_to_name(ret));
    if (adapter_ready) {
        esp_err_t cleanup = esp_lv_adapter_deinit();
        if (cleanup != ESP_OK) {
            ESP_LOGE(TAG, "Adapter cleanup: %s", esp_err_to_name(cleanup));
            return ret;
        }
    }
    const char *names[] = {"lcd_brightness", touch_name, "display_lcd"};
    const bool ready[] = {brightness_ready, s_touch_ready, true};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        if (ready[i] && names[i]) {
            esp_err_t cleanup = esp_board_manager_deinit_device_by_name(names[i]);
            if (cleanup != ESP_OK) {
                ESP_LOGW(TAG, "%s cleanup: %s", names[i], esp_err_to_name(cleanup));
            }
        }
    }
    s_display = NULL;
    s_touch_ready = false;
    s_width = 0;
    s_height = 0;
    return ret;
}

bool test_display_has_touch(void)
{
    return touch_device_name() != NULL;
}

bool test_display_touch_ready(void)
{
    return s_touch_ready;
}

int test_display_width(void)
{
    return s_width;
}

int test_display_height(void)
{
    return s_height;
}

bool test_display_lock(int timeout_ms)
{
    return esp_lv_adapter_lock(timeout_ms) == ESP_OK;
}

void test_display_unlock(void)
{
    esp_lv_adapter_unlock();
}

void test_display_read_points(test_touch_point_t *points, size_t capacity, size_t *count)
{
    if (!count) return;
    *count = 0;
    if (!points || !capacity) return;
#if CONFIG_ESP_BOARD_DEV_LCD_TOUCH_SUPPORT && !CONFIG_GUITION_TOUCH_NONE
    portENTER_CRITICAL(&s_points_lock);
    *count = s_point_count < capacity ? s_point_count : capacity;
    memcpy(points, s_points, *count * sizeof(*points));
    portEXIT_CRITICAL(&s_points_lock);
#endif
}
