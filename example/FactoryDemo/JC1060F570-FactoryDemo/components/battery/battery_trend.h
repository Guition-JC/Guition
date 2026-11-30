#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "include/battery_supply_mode.h"

#define BATTERY_SAMPLE_PERIOD_MS 2000
#define BATTERY_TREND_SAMPLES 11

typedef struct {
    int mv[BATTERY_TREND_SAMPLES];
    unsigned count;
} battery_trend_t;

/** Append one regularly spaced cell voltage and evaluate the rolling window. */
bool battery_trend_push(battery_trend_t *window, int mv, int minimum_rise_mv, int *rise_mv);

typedef struct {
    int samples[BATTERY_TREND_SAMPLES + 3];
    unsigned count;
    battery_supply_mode_t mode;
} battery_supply_t;

/** Append a settled-load sample. Clear count when the samples cease to be continuous. */
void battery_supply_update(battery_supply_t *supply, int cell_mv, battery_supply_mode_t evidence,
                           int min_step_mv);

/** Estimate unloaded voltage from calibrated terminal voltage and the observed supply mode. */
int battery_supply_ocv(int cell_mv, battery_supply_mode_t mode, int charge_bias_mv, int load_sag_mv,
                       int empty_mv, int full_mv);

typedef struct {
    bool initialized;
    int percent;
    int direction;
    int64_t direction_since_ms;
} battery_level_t;

/** Apply one valid estimate at the service cadence. Clear direction across sample gaps. */
void battery_level_update(battery_level_t *level, int target, int64_t now_ms);
