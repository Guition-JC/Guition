#include "battery_service.h"

#include "sdkconfig.h"

#if CONFIG_BATTERY_MONITOR_ENABLED
#include <string.h>
#include "adc_battery_estimation.h"
#include "battery_trend.h"
#include "battery_mapping.h"
#if CONFIG_ESP_BOARD_JC8048F550
#include "battery_ocv.h"
#endif
#include "display.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "usb_storage_controller.h"

#define BATTERY_GPIO 57
#define UPPER_RESISTOR_KOHM 100
#define LOWER_RESISTOR_KOHM 68
#define STARTUP_BACKLIGHT_HOLD_MS 200
#define BACKLIGHT_SETTLE_MS 20000

#if CONFIG_ESP_BOARD_JC1060F570C
#define ADC_GAIN_PERMILLE CONFIG_BATTERY_ADC_GAIN_PERMILLE
#define CELL_MV_PER_PIN_V CONFIG_BATTERY_CELL_MV_PER_PIN_V
#define CHARGE_BIAS_MV CONFIG_BATTERY_CHARGE_BIAS_MV
#define LOAD_SAG_MV CONFIG_BATTERY_LOAD_SAG_MV
#define HAS_SUPPLY_STEP_CALIBRATION true
#else
#define ADC_GAIN_PERMILLE CONFIG_BATTERY_JC8048F550_ADC_GAIN_PERMILLE
#define CELL_MV_PER_PIN_V CONFIG_BATTERY_JC8048F550_CELL_MV_PER_PIN_V
#define CHARGE_BIAS_MV 0
#define LOAD_SAG_MV 0
#define HAS_SUPPLY_STEP_CALIBRATION false
#endif

static const char *TAG = "battery";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static battery_snapshot_t s_snapshot;
static int s_factory_percent;
static battery_calibration_t s_calibration;
static uint32_t s_calibration_generation;
static StaticSemaphore_t s_calibration_mutex_storage;
static SemaphoreHandle_t s_calibration_mutex;
static const char s_calibration_namespace[] = "battery_cal";
static const char s_calibration_key[] = "endpoints_mv";
static TaskHandle_t s_task;
static const float s_adc_gain = ADC_GAIN_PERMILLE / 1000.0f;
static uint32_t s_snapshot_backlight_generation;
static uint32_t s_snapshot_sleep_epoch;
// Odd epochs cover the entire dimmed interval, including PWM transitions.
static uint32_t s_sleep_epoch;

static bool calibration_valid(battery_calibration_t calibration)
{
    return calibration.minimum_mv >= BATTERY_CALIBRATION_MIN_MV &&
           calibration.maximum_mv <= BATTERY_CALIBRATION_MAX_MV &&
           calibration.minimum_mv < calibration.maximum_mv;
}

static battery_calibration_t load_calibration(void)
{
    nvs_handle_t handle;
    uint32_t packed = 0;
    esp_err_t ret = nvs_open(s_calibration_namespace, NVS_READONLY, &handle);
    if (ret == ESP_OK) {
        ret = nvs_get_u32(handle, s_calibration_key, &packed);
        nvs_close(handle);
    }
    if (ret == ESP_OK && packed != 0) {
        const battery_calibration_t calibration = {
            .minimum_mv = (int)(packed & UINT16_MAX),
            .maximum_mv = (int)(packed >> 16),
        };
        if (calibration_valid(calibration)) {
            return calibration;
        }
        ESP_LOGW(TAG, "Invalid battery calibration in NVS");
    } else if (ret != ESP_OK && ret != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGW(TAG, "Cannot load battery calibration: %s", esp_err_to_name(ret));
    }
    return (battery_calibration_t){0};
}

static int calibrated_capacity(battery_calibration_t calibration, int cell_mv, int factory_percent)
{
    if (calibration.maximum_mv == 0) {
        return factory_percent;
    }
    return battery_capacity_from_endpoints(cell_mv, calibration.minimum_mv, calibration.maximum_mv);
}

battery_calibration_t battery_service_get_calibration(void)
{
    portENTER_CRITICAL(&s_lock);
    const battery_calibration_t calibration = s_calibration;
    portEXIT_CRITICAL(&s_lock);
    return calibration;
}

esp_err_t battery_service_set_calibration(battery_calibration_t calibration)
{
    const bool factory = calibration.minimum_mv == 0 && calibration.maximum_mv == 0;
    if (!factory && !calibration_valid(calibration)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_calibration_mutex == NULL || xSemaphoreTake(s_calibration_mutex, 0) != pdTRUE) {
        return ESP_ERR_INVALID_STATE;
    }

    const battery_calibration_t current = battery_service_get_calibration();
    esp_err_t ret = ESP_OK;
    if (current.minimum_mv != calibration.minimum_mv || current.maximum_mv != calibration.maximum_mv) {
        const uint32_t packed = ((uint32_t)calibration.maximum_mv << 16) | (uint32_t)calibration.minimum_mv;
        nvs_handle_t handle;
        ret = nvs_open(s_calibration_namespace, NVS_READWRITE, &handle);
        if (ret == ESP_OK) {
            ret = nvs_set_u32(handle, s_calibration_key, packed);
            if (ret == ESP_OK) {
                ret = nvs_commit(handle);
            }
            nvs_close(handle);
        }
        if (ret == ESP_OK) {
            portENTER_CRITICAL(&s_lock);
            s_calibration = calibration;
            ++s_calibration_generation;
            if (s_snapshot.capacity_valid) {
                s_snapshot.percent = calibrated_capacity(calibration, s_snapshot.cell_mv, s_factory_percent);
            }
            portEXIT_CRITICAL(&s_lock);
        }
    }
    xSemaphoreGive(s_calibration_mutex);
    return ret;
}

void battery_service_set_sleeping(bool sleeping)
{
    portENTER_CRITICAL(&s_lock);
    if ((s_sleep_epoch & 1U) != (unsigned)sleeping) {
        ++s_sleep_epoch;
    }
    portEXIT_CRITICAL(&s_lock);
}

static esp_err_t create_estimator(adc_battery_estimation_handle_t *adc)
{
    adc_battery_estimation_t cfg = {
        .internal = {.adc_bitwidth = ADC_BITWIDTH_DEFAULT, .adc_atten = ADC_ATTEN_DB_0},
        .upper_resistor = UPPER_RESISTOR_KOHM * 1000.0f,
        .lower_resistor = LOWER_RESISTOR_KOHM * 1000.0f,
    };
    esp_err_t ret = adc_oneshot_io_to_channel(BATTERY_GPIO, &cfg.internal.adc_unit, &cfg.adc_channel);
    if (ret != ESP_OK) {
        return ret;
    }
    *adc = adc_battery_estimation_create(&cfg);
    return *adc == NULL ? ESP_FAIL : ESP_OK;
}

// The estimator returns cell volts using the physical divider and the SDK calibration.
static esp_err_t read_voltage(adc_battery_estimation_handle_t adc, int *adc_pin_mv, int *corrected_mv, int *cell_mv)
{
    float volts;
    esp_err_t ret = adc_battery_estimation_get_voltage(adc, &volts);
    if (ret == ESP_OK) {
        const float pin_volts = volts * LOWER_RESISTOR_KOHM / (UPPER_RESISTOR_KOHM + LOWER_RESISTOR_KOHM);
        *adc_pin_mv = (int)(pin_volts * 1000.0f + 0.5f);
        const float corrected_volts = pin_volts * s_adc_gain;
        *corrected_mv = (int)(corrected_volts * 1000.0f + 0.5f);
        *cell_mv = (int)(corrected_volts * CELL_MV_PER_PIN_V + 0.5f);
    }
    return ret;
}

static int estimate_capacity(int corrected_pin_mv, int cell_mv, battery_supply_mode_t mode, int *estimate_mv)
{
#if CONFIG_ESP_BOARD_JC1060F570C
    (void)cell_mv;
    return battery_capacity_from_pin(corrected_pin_mv, mode, estimate_mv);
#else
    (void)corrected_pin_mv;
    (void)mode;
    *estimate_mv = cell_mv;
    return battery_capacity_from_ocv(cell_mv);
#endif
}

static int supply_step_threshold(void)
{
    const int half_swing = (CHARGE_BIAS_MV + LOAD_SAG_MV) / 2;
    return half_swing > CONFIG_BATTERY_FAST_RISE_MV ? half_swing : CONFIG_BATTERY_FAST_RISE_MV;
}

// Across a short pause at the same PWM load, only the last plateau is comparable.
// Across longer gaps a different terminal voltage alone cannot identify a supply change.
static void resume_supply_samples(battery_supply_t *supply, int mv, bool same_load, int64_t gap_ms)
{
    if (!supply->count) {
        return;
    }
    const int previous = supply->samples[supply->count - 1];
    const int delta = mv >= previous ? mv - previous : previous - mv;
    if (same_load && delta < supply_step_threshold()) {
        supply->count = 0;
    } else if (same_load && gap_ms <= 120000 && supply->count >= 3) {
        memmove(supply->samples, supply->samples + supply->count - 3, 3 * sizeof(supply->samples[0]));
        supply->count = 3;
    } else {
        *supply = (battery_supply_t){0};
    }
}

static void battery_task(void *arg)
{
    (void)arg;
    adc_battery_estimation_handle_t adc = NULL;
    portENTER_CRITICAL(&s_lock);
    battery_snapshot_t state = s_snapshot;
    uint32_t calibration_generation = s_calibration_generation;
    portEXIT_CRITICAL(&s_lock);
    battery_trend_t window = {0};
    battery_supply_t supply = {.mode = state.supply_mode};
    if (state.cell_mv > 0) {
        supply.samples[supply.count++] = state.cell_mv;
    }
    int64_t next_report_ms = 0;
#if CONFIG_BATTERY_STATE_SOFTWARE_ESTIMATION
    int64_t next_capacity_ms = 0;
#endif
    int64_t last_voltage_ms = 0;
    bool pc_was_connected = false;
    uint32_t backlight_generation = 0;
    uint32_t sleep_epoch = 0;
    uint8_t sampled_brightness = 0;
    bool sample_gap = true;
    battery_level_t displayed = {.initialized = state.capacity_valid, .percent = state.percent};
    int64_t resume_sampling_ms = 0;
#if CONFIG_BATTERY_STATE_SOFTWARE_ESTIMATION
    unsigned long_samples = 0;
    unsigned unplugged_samples = 0;
#endif

    for (;;) {
        const int64_t now_ms = esp_timer_get_time() / 1000;
        const uint32_t generation = display_backlight_generation();
        const bool pc = usb_storage_pc_connected();
        const bool pc_changed = pc != pc_was_connected;
        pc_was_connected = pc;
        portENTER_CRITICAL(&s_lock);
        const uint32_t epoch = s_sleep_epoch;
        portEXIT_CRITICAL(&s_lock);
        if (epoch & 1U) {
            vTaskDelay(pdMS_TO_TICKS(BATTERY_SAMPLE_PERIOD_MS));
            continue;
        }
        const uint8_t brightness = display_backlight_get();
        if (generation != backlight_generation || epoch != sleep_epoch) {
            sample_gap = true;
            sleep_epoch = epoch;
            backlight_generation = generation;
            resume_sampling_ms = now_ms + BACKLIGHT_SETTLE_MS;
            displayed.direction = 0;
            // The component retains its previous charging verdict even on a flat
            // voltage trace. Recreate it to discard that verdict and its samples.
            adc_battery_estimation_destroy(adc);
            adc = NULL;
            window.count = 0;
            state.charging = false;
            state.charging_known = false;
#if CONFIG_BATTERY_STATE_SOFTWARE_ESTIMATION
            next_capacity_ms = 0;
            long_samples = 0;
            unplugged_samples = 0;
#endif
        }
        if (!display_backlight_is_lit() || now_ms < resume_sampling_ms) {
            vTaskDelay(pdMS_TO_TICKS(BATTERY_SAMPLE_PERIOD_MS));
            continue;
        }
        if (adc == NULL && create_estimator(&adc) != ESP_OK) {
            displayed.direction = 0;
            state.capacity_valid = false;
            state.adc_pin_mv = 0;
            state.cell_mv = 0;
            state.estimate_mv = 0;
            portENTER_CRITICAL(&s_lock);
            if (s_sleep_epoch == epoch && display_backlight_generation() == generation) {
                s_snapshot = state;
                s_snapshot_backlight_generation = generation;
                s_snapshot_sleep_epoch = epoch;
            }
            portEXIT_CRITICAL(&s_lock);
            vTaskDelay(pdMS_TO_TICKS(BATTERY_SAMPLE_PERIOD_MS));
            continue;
        }
        if (pc || pc_changed) {
            window.count = 0;
            state.charging_known = false;
            state.charging = false;
#if CONFIG_BATTERY_STATE_SOFTWARE_ESTIMATION
            unplugged_samples = 0;
#endif
        }

        int corrected_mv = 0;
        int adc_pin_mv = 0;
        int mv = 0;
        const bool voltage_valid = read_voltage(adc, &adc_pin_mv, &corrected_mv, &mv) == ESP_OK;
        if (!voltage_valid || now_ms - last_voltage_ms > 2 * BATTERY_SAMPLE_PERIOD_MS) {
            window.count = 0;
            sample_gap = true;
            displayed.direction = 0;
        }
        if (!pc && voltage_valid) {
            int rise_mv;
            if (battery_trend_push(&window, mv, CONFIG_BATTERY_FAST_RISE_MV, &rise_mv)) {
                if (!state.charging) {
                    ESP_LOGI(TAG, "Charging estimate: cell=%d mV, rise=%d mV", mv, rise_mv);
                }
                state.charging_known = true;
                state.charging = true;
            }
            ESP_LOGD(TAG, "cell=%d mV, samples=%u, rise=%d mV", mv, window.count, rise_mv);
        } else if (!pc) {
            window.count = 0;
            state.charging = false;
            state.charging_known = false;
            state.capacity_valid = false;
#if CONFIG_BATTERY_STATE_SOFTWARE_ESTIMATION
            unplugged_samples = 0;
#endif
        }

#if CONFIG_BATTERY_STATE_SOFTWARE_ESTIMATION
        // A capacity read advances the component's long-window charge detector.
        // The service calculates display capacity from its own voltage samples.
        if (voltage_valid && now_ms >= next_capacity_ms) {
            float capacity;
            if (adc_battery_estimation_get_capacity(adc, &capacity) == ESP_OK) {
                // Spacing calls from their completion ensures one sample per
                // successful call after the estimator's first uptime interval.
                if (now_ms >= CONFIG_SOFTWARE_ESTIMATION_SAMPLE_INTERVAL) {
                    ++long_samples;
                    if (!pc && unplugged_samples < CONFIG_SOFTWARE_ESTIMATION_SAMPLE_COUNT) {
                        ++unplugged_samples;
                    }
                    if (long_samples == CONFIG_SOFTWARE_ESTIMATION_SAMPLE_COUNT) {
                        long_samples = 0;
                        bool charging;
                        if (unplugged_samples == CONFIG_SOFTWARE_ESTIMATION_SAMPLE_COUNT &&
                            adc_battery_estimation_get_charging_state(adc, &charging) == ESP_OK) {
                            if (state.charging && !charging) {
                                window.count = 0;
                            }
                            state.charging_known = true;
                            state.charging = charging;
                            ESP_LOGI(TAG, "Component charging estimate=%d", charging);
                        }
                    }
                }
                next_capacity_ms = esp_timer_get_time() / 1000 + CONFIG_SOFTWARE_ESTIMATION_SAMPLE_INTERVAL;
            }
        }
#endif

        // An ADC call can overlap dimming. Only commit history from samples
        // taken and published in the same awake interval at the same brightness.
        battery_supply_t candidate = supply;
        int factory_percent = 0;
        int estimate_mv = 0;
        state.capacity_valid = voltage_valid;
        if (voltage_valid && HAS_SUPPLY_STEP_CALIBRATION) {
            if (sample_gap) {
                resume_supply_samples(&candidate, mv, sampled_brightness == brightness, now_ms - last_voltage_ms);
            }
            int threshold = supply_step_threshold();
            // From a relaxed cell, attaching a charger produces only the charge-side
            // part of the swing. Require an independent rising trend as well as two plateaus.
            if (candidate.mode == BATTERY_SUPPLY_UNKNOWN && state.charging_known && state.charging &&
                candidate.count && mv - candidate.samples[0] >= CONFIG_BATTERY_FAST_RISE_MV) {
                const int half_bias = CHARGE_BIAS_MV / 2;
                threshold = half_bias > CONFIG_BATTERY_FAST_RISE_MV ? half_bias : CONFIG_BATTERY_FAST_RISE_MV;
            }
            battery_supply_update(&candidate, mv, pc ? BATTERY_SUPPLY_EXTERNAL : BATTERY_SUPPLY_UNKNOWN, threshold);
            if (candidate.mode != supply.mode) {
                window.count = 0;
                state.charging_known = candidate.mode != BATTERY_SUPPLY_UNKNOWN;
                state.charging = candidate.mode == BATTERY_SUPPLY_EXTERNAL;
#if CONFIG_BATTERY_STATE_SOFTWARE_ESTIMATION
                unplugged_samples = 0;
#endif
            }
        } else if (!HAS_SUPPLY_STEP_CALIBRATION) {
            candidate.mode = pc ? BATTERY_SUPPLY_EXTERNAL : BATTERY_SUPPLY_UNKNOWN;
        }
        if (voltage_valid) {
            factory_percent = estimate_capacity(corrected_mv, mv, candidate.mode, &estimate_mv);
        }

        portENTER_CRITICAL(&s_lock);
        const bool publish = s_sleep_epoch == epoch && generation == display_backlight_generation() &&
                             display_backlight_is_lit();
        if (publish) {
            if (voltage_valid) {
                supply = candidate;
                last_voltage_ms = now_ms;
                sampled_brightness = brightness;
                sample_gap = false;
                s_factory_percent = factory_percent;
                if (calibration_generation != s_calibration_generation) {
                    displayed = (battery_level_t){
                        .initialized = s_snapshot.capacity_valid,
                        .percent = s_snapshot.percent,
                    };
                    calibration_generation = s_calibration_generation;
                }
                const int target = calibrated_capacity(s_calibration, mv, factory_percent);
                battery_level_update(&displayed, target, now_ms);
            } else {
                displayed.direction = 0;
            }
            state.estimate_mv = estimate_mv;
            state.supply_mode = supply.mode;
            state.adc_pin_mv = adc_pin_mv;
            state.cell_mv = mv;
            state.percent = displayed.percent;
            s_snapshot = state;
            s_snapshot_backlight_generation = generation;
            s_snapshot_sleep_epoch = epoch;
        }
        portEXIT_CRITICAL(&s_lock);
        if (publish && state.capacity_valid && now_ms >= next_report_ms) {
            ESP_LOGI(TAG, "ADC GPIO%d=%d mV, corrected pin=%d mV, BAT+=%d mV, estimate=%d mV, display=%d%%, backlight=%u%%",
                     BATTERY_GPIO, adc_pin_mv, corrected_mv, mv, estimate_mv, displayed.percent, (unsigned)brightness);
            next_report_ms = now_ms + 60000;
        }
        vTaskDelay(pdMS_TO_TICKS(BATTERY_SAMPLE_PERIOD_MS));
    }
}

static void read_startup_capacity(void)
{
    const uint32_t generation = display_backlight_generation();
    if (!display_backlight_is_lit()) {
        return;
    }
    // Let the panel take its running load before taking the first voltage sample.
    vTaskDelay(pdMS_TO_TICKS(STARTUP_BACKLIGHT_HOLD_MS));
    if (generation != display_backlight_generation() || !display_backlight_is_lit()) {
        return;
    }
    adc_battery_estimation_handle_t adc;
    esp_err_t ret = create_estimator(&adc);
    if (ret != ESP_OK) {
        return;
    }
    int corrected_mv = 0;
    int adc_pin_mv = 0;
    int mv = 0;
    ret = read_voltage(adc, &adc_pin_mv, &corrected_mv, &mv);
    adc_battery_estimation_destroy(adc);
    if (ret == ESP_OK && generation == display_backlight_generation() && display_backlight_is_lit()) {
        const battery_supply_mode_t mode = usb_storage_pc_connected() ? BATTERY_SUPPLY_EXTERNAL : BATTERY_SUPPLY_UNKNOWN;
        int estimate_mv;
        const int factory_percent = estimate_capacity(corrected_mv, mv, mode, &estimate_mv);
        portENTER_CRITICAL(&s_lock);
        const int percent = calibrated_capacity(s_calibration, mv, factory_percent);
        s_factory_percent = factory_percent;
        s_snapshot.capacity_valid = true;
        s_snapshot.percent = percent;
        s_snapshot.adc_pin_mv = adc_pin_mv;
        s_snapshot.cell_mv = mv;
        s_snapshot.estimate_mv = estimate_mv;
        s_snapshot.supply_mode = mode;
        s_snapshot_backlight_generation = generation;
        portEXIT_CRITICAL(&s_lock);
        ESP_LOGI(TAG, "Startup ADC GPIO%d=%d mV, corrected pin=%d mV, BAT+=%d mV, estimate=%d mV, display=%d%%, backlight=%u%%",
                 BATTERY_GPIO, adc_pin_mv, corrected_mv, mv, estimate_mv, percent, (unsigned)display_backlight_get());
    }
}

esp_err_t battery_service_start(void)
{
    if (s_task != NULL) {
        return ESP_OK;
    }
    if (s_calibration_mutex == NULL) {
        const battery_calibration_t calibration = load_calibration();
        portENTER_CRITICAL(&s_lock);
        s_calibration = calibration;
        portEXIT_CRITICAL(&s_lock);
        s_calibration_mutex = xSemaphoreCreateMutexStatic(&s_calibration_mutex_storage);
    }
    read_startup_capacity();
    if (xTaskCreate(battery_task, "battery", 4096, NULL, tskIDLE_PRIORITY + 1, &s_task) != pdPASS) {
        portENTER_CRITICAL(&s_lock);
        s_snapshot.capacity_valid = false;
        portEXIT_CRITICAL(&s_lock);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

battery_snapshot_t battery_service_get_snapshot(void)
{
    portENTER_CRITICAL(&s_lock);
    battery_snapshot_t state = s_snapshot;
    if (s_snapshot_backlight_generation != display_backlight_generation() || s_snapshot_sleep_epoch != s_sleep_epoch) {
        state.charging = false;
        state.charging_known = false;
    }
    portEXIT_CRITICAL(&s_lock);
    if (usb_storage_pc_connected()) {
        state.charging_known = true;
        state.charging = true;
    }
    return state;
}
#else
void battery_service_set_sleeping(bool sleeping)
{
    (void)sleeping;
}

esp_err_t battery_service_start(void)
{
    return ESP_ERR_NOT_SUPPORTED;
}

battery_snapshot_t battery_service_get_snapshot(void)
{
    return (battery_snapshot_t){0};
}

battery_calibration_t battery_service_get_calibration(void)
{
    return (battery_calibration_t){0};
}

esp_err_t battery_service_set_calibration(battery_calibration_t calibration)
{
    (void)calibration;
    return ESP_ERR_NOT_SUPPORTED;
}
#endif
