#include "sdkconfig.h"
#include "test_accessories.h"
#include "esp_board_manager.h"
#include <stddef.h>

#if CONFIG_ESP_BOARD_DEV_LED_STRIP_SUPPORT
#include "dev_led_strip.h"
static dev_led_strip_handles_t *strip;
static uint32_t strip_pixels;
static bool strip_owned;
#endif
#if CONFIG_ESP_BOARD_DEV_KNOB_SUPPORT
#include "dev_knob.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
#include <limits.h>
#if CONFIG_ESP_BOARD_JC3636K718 || CONFIG_ESP_BOARD_JC3636K518 || \
    CONFIG_ESP_BOARD_JC3636F118 || CONFIG_ESP_BOARD_JC3636F318
#define TEST_KNOB_DIRECTIONAL_PULSES 1
#include "driver/gpio.h"
#include <string.h>
#else
#define TEST_KNOB_DIRECTIONAL_PULSES 0
#endif
static dev_knob_handles_t *knob;
static bool knob_owned, knob_left_registered, knob_right_registered;
static portMUX_TYPE knob_lock = portMUX_INITIALIZER_UNLOCKED;
static bool knob_active;
static int knob_count, knob_direction;
#if TEST_KNOB_DIRECTIONAL_PULSES
static esp_timer_handle_t knob_pulse_timer;
static bool knob_pulse_running;
static uint8_t knob_pulse_pins[2], knob_pulse_low_ticks[2], knob_pulse_previous[2];
static bool knob_pulse_reverse;
#endif
/* Persistent application resources. Driver lifetime operations run on its own
 * ESP_TIMER_TASK, so its periodic callback cannot traverse a freed handle. */
static esp_timer_handle_t knob_job_timer;
static SemaphoreHandle_t knob_job_done;
static bool knob_job_start;
static esp_err_t knob_job_result;
static esp_err_t knob_start_in_timer(void);
static esp_err_t knob_stop_in_timer(void);

static void knob_job(void *arg)
{
    (void)arg;
    knob_job_result = knob_job_start ? knob_start_in_timer() : knob_stop_in_timer();
    xSemaphoreGive(knob_job_done);
}

static esp_err_t run_knob_job(bool start)
{
    if (!knob_job_timer) {
        knob_job_done = xSemaphoreCreateBinary();
        if (!knob_job_done)
            return ESP_ERR_NO_MEM;
        const esp_timer_create_args_t args = {
            .callback = knob_job,
            .dispatch_method = ESP_TIMER_TASK,
            .name = "test_knob_job",
        };
        esp_err_t err = esp_timer_create(&args, &knob_job_timer);
        if (err != ESP_OK) {
            vSemaphoreDelete(knob_job_done);
            knob_job_done = NULL;
            return err;
        }
    }
    knob_job_start = start;
    esp_err_t err = esp_timer_start_once(knob_job_timer, 1);
    if (err != ESP_OK)
        return err;
    xSemaphoreTake(knob_job_done, portMAX_DELAY);
    return knob_job_result;
}

static void knob_event(void *handle, void *data)
{
    (void)handle;
    int direction = (int)(intptr_t)data;
    portENTER_CRITICAL(&knob_lock);
    if (knob_active) {
        if ((direction > 0 && knob_count < INT_MAX) || (direction < 0 && knob_count > INT_MIN))
            knob_count += direction;
        knob_direction = direction;
    }
    portEXIT_CRITICAL(&knob_lock);
}
#if TEST_KNOB_DIRECTIONAL_PULSES
static void knob_pulse_sample(void *arg)
{
    (void)arg;
    if (!knob_active)
        return;
    for (unsigned channel = 0; channel < 2; ++channel) {
        int level = gpio_get_level(knob_pulse_pins[channel]);
        if (!level) {
            if (knob_pulse_low_ticks[channel] < 2)
                ++knob_pulse_low_ticks[channel];
        } else {
            /* These JC3636 boards use independent directional contacts: a stable low
             * followed by release emits one step, not an A/B phase sequence. */
            if (!knob_pulse_previous[channel] && knob_pulse_low_ticks[channel] >= 2) {
                int direction = channel ? 1 : -1;
                if (knob_pulse_reverse)
                    direction = -direction;
                knob_event(NULL, (void *)(intptr_t)direction);
            }
            knob_pulse_low_ticks[channel] = 0;
        }
        knob_pulse_previous[channel] = level;
    }
}

static esp_err_t prepare_knob_pulses(void)
{
    dev_knob_config_t *config = NULL;
    esp_err_t err = esp_board_manager_get_device_config("knob", (void **)&config);
    if (err != ESP_OK)
        return err;
    if (!config || !config->sub_type || strcmp(config->sub_type, "gpio") || config->use_rtc)
        return ESP_ERR_NOT_SUPPORTED;
    knob_pulse_pins[0] = config->knob_config.gpio_encoder_a;
    knob_pulse_pins[1] = config->knob_config.gpio_encoder_b;
    knob_pulse_reverse = config->knob_config.default_direction != 0;
    for (unsigned channel = 0; channel < 2; ++channel) {
        knob_pulse_previous[channel] = gpio_get_level(knob_pulse_pins[channel]);
        knob_pulse_low_ticks[channel] = 0;
    }
    if (!knob_pulse_timer) {
        const esp_timer_create_args_t args = {
            .callback = knob_pulse_sample,
            .dispatch_method = ESP_TIMER_TASK,
            .name = "test_knob_pulse",
        };
        err = esp_timer_create(&args, &knob_pulse_timer);
    }
    return err;
}
#endif
#endif

bool test_strip_supported(void)
{
#if CONFIG_ESP_BOARD_DEV_LED_STRIP_SUPPORT
    return esp_board_manager_check_name("led_strip");
#else
    return false;
#endif
}

esp_err_t test_strip_start(void)
{
#if CONFIG_ESP_BOARD_DEV_LED_STRIP_SUPPORT
    if (strip_owned)
        return ESP_ERR_INVALID_STATE;
    if (!test_strip_supported())
        return ESP_ERR_NOT_SUPPORTED;
    dev_led_strip_config_t *config = NULL;
    esp_err_t err = esp_board_manager_get_device_config("led_strip", (void **)&config);
    if (err != ESP_OK)
        return err;
    if (!config || !config->strip_config.max_leds)
        return ESP_ERR_INVALID_STATE;
    err = esp_board_manager_init_device_by_name("led_strip");
    if (err != ESP_OK)
        return err;
    strip_owned = true;
    strip_pixels = config->strip_config.max_leds;
    err = esp_board_manager_get_device_handle("led_strip", (void **)&strip);
    if (err == ESP_OK && (!strip || !strip->strip_handle))
        err = ESP_ERR_INVALID_STATE;
    if (err == ESP_OK)
        err = led_strip_clear(strip->strip_handle);
    if (err != ESP_OK)
        test_strip_stop();
    return err;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t test_strip_set_hsv(uint16_t hue, uint8_t saturation, uint8_t value)
{
#if CONFIG_ESP_BOARD_DEV_LED_STRIP_SUPPORT
    if (!strip_owned || !strip || !strip->strip_handle)
        return ESP_ERR_INVALID_STATE;
    if (hue > 359)
        return ESP_ERR_INVALID_ARG;
    for (uint32_t i = 0; i < strip_pixels; ++i) {
        esp_err_t err = led_strip_set_pixel_hsv(strip->strip_handle, i, hue, saturation, value);
        if (err != ESP_OK)
            return err;
    }
    return led_strip_refresh(strip->strip_handle);
#else
    (void)hue; (void)saturation; (void)value;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t test_strip_stop(void)
{
#if CONFIG_ESP_BOARD_DEV_LED_STRIP_SUPPORT
    if (!strip_owned)
        return ESP_OK;
    esp_err_t err = ESP_OK;
    if (strip && strip->strip_handle)
        err = led_strip_clear(strip->strip_handle);
    esp_err_t release = esp_board_manager_deinit_device_by_name("led_strip");
    if (release == ESP_OK) {
        strip_owned = false;
        strip = NULL;
        strip_pixels = 0;
    }
    return err != ESP_OK ? err : release;
#else
    return ESP_OK;
#endif
}

bool test_knob_supported(void)
{
#if CONFIG_ESP_BOARD_DEV_KNOB_SUPPORT
    return esp_board_manager_check_name("knob");
#else
    return false;
#endif
}

#if CONFIG_ESP_BOARD_DEV_KNOB_SUPPORT
static esp_err_t knob_start_in_timer(void)
{
    if (knob_owned)
        return ESP_ERR_INVALID_STATE;
    if (!test_knob_supported())
        return ESP_ERR_NOT_SUPPORTED;
    esp_err_t err = esp_board_manager_init_device_by_name("knob");
    if (err != ESP_OK)
        return err;
    knob_owned = true;
    err = esp_board_manager_get_device_handle("knob", (void **)&knob);
    if (err == ESP_OK && (!knob || !knob->knob_handle))
        err = ESP_ERR_INVALID_STATE;
#if TEST_KNOB_DIRECTIONAL_PULSES
    if (err == ESP_OK)
        err = prepare_knob_pulses();
#else
    if (err == ESP_OK) {
        err = iot_knob_register_cb(knob->knob_handle, KNOB_LEFT, knob_event, (void *)(intptr_t)-1);
        knob_left_registered = err == ESP_OK;
    }
    if (err == ESP_OK) {
        err = iot_knob_register_cb(knob->knob_handle, KNOB_RIGHT, knob_event, (void *)(intptr_t)1);
        knob_right_registered = err == ESP_OK;
    }
#endif
    if (err != ESP_OK) {
        knob_stop_in_timer();
        return err;
    }
    portENTER_CRITICAL(&knob_lock);
    knob_count = knob_direction = 0;
    knob_active = true;
    portEXIT_CRITICAL(&knob_lock);
#if TEST_KNOB_DIRECTIONAL_PULSES
    err = esp_timer_start_periodic(knob_pulse_timer, 3000);
    if (err != ESP_OK) {
        knob_stop_in_timer();
        return err;
    }
    knob_pulse_running = true;
#endif
    return ESP_OK;
}
#endif

esp_err_t test_knob_start(void)
{
#if CONFIG_ESP_BOARD_DEV_KNOB_SUPPORT
    return run_knob_job(true);
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

void test_knob_read(int *count, int *direction)
{
#if CONFIG_ESP_BOARD_DEV_KNOB_SUPPORT
    portENTER_CRITICAL(&knob_lock);
    if (count) *count = knob_count;
    if (direction) *direction = knob_direction;
    portEXIT_CRITICAL(&knob_lock);
#else
    if (count) *count = 0;
    if (direction) *direction = 0;
#endif
}

#if CONFIG_ESP_BOARD_DEV_KNOB_SUPPORT
static esp_err_t knob_stop_in_timer(void)
{
    portENTER_CRITICAL(&knob_lock);
    knob_active = false;
    portEXIT_CRITICAL(&knob_lock);
    if (!knob_owned)
        return ESP_OK;
    esp_err_t err = ESP_OK;
#if TEST_KNOB_DIRECTIONAL_PULSES
    if (knob_pulse_running) {
        err = esp_timer_stop(knob_pulse_timer);
        if (err != ESP_OK)
            return err;
        knob_pulse_running = false;
    }
#endif
    if (knob_left_registered) {
        err = iot_knob_unregister_cb(knob->knob_handle, KNOB_LEFT);
        if (err == ESP_OK) knob_left_registered = false;
    }
    if (knob_right_registered) {
        esp_err_t right = iot_knob_unregister_cb(knob->knob_handle, KNOB_RIGHT);
        if (right == ESP_OK) knob_right_registered = false;
        if (err == ESP_OK) err = right;
    }
    if (err != ESP_OK)
        return err;
    err = esp_board_manager_deinit_device_by_name("knob");
    if (err == ESP_OK) {
        knob_owned = false;
        knob = NULL;
    }
    return err;
}
#endif

esp_err_t test_knob_stop(void)
{
#if CONFIG_ESP_BOARD_DEV_KNOB_SUPPORT
    if (!knob_job_timer)
        return ESP_OK;
    return run_knob_job(false);
#else
    return ESP_OK;
#endif
}
