#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include "battery_supply_mode.h"

#define BATTERY_CALIBRATION_MIN_MV 2500
#define BATTERY_CALIBRATION_MAX_MV 4500

typedef struct {
    int minimum_mv;
    int maximum_mv;
} battery_calibration_t;

typedef struct {
    bool capacity_valid;
    int percent;
    bool charging_known;
    bool charging;
    int adc_pin_mv;  /**< SDK-calibrated GPIO57 reading before board gain correction, 0 if unavailable. */
    int cell_mv;     /**< Battery terminal voltage with board gain and divider applied, 0 if unavailable. */
    int estimate_mv; /**< Estimated B terminal voltage, 0 if unavailable. */
    battery_supply_mode_t supply_mode;
} battery_snapshot_t;

/** Start the board's lifetime battery monitor during system initialization. */
esp_err_t battery_service_start(void);
/** Suspend sampling before dimming and resume after restoring the awake brightness. */
void battery_service_set_sleeping(bool sleeping);
battery_snapshot_t battery_service_get_snapshot(void);

/** Read the saved BAT+ voltage endpoints. Both are zero when using the factory curve. */
battery_calibration_t battery_service_get_calibration(void);
/** Save the BAT+ voltages for 0% and 100%. Pass {0, 0} to restore the factory curve. */
esp_err_t battery_service_set_calibration(battery_calibration_t calibration);
