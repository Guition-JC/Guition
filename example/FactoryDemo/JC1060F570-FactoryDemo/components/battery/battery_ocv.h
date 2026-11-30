#pragma once

#include <stddef.h>
#include "adc_battery_estimation.h"

/* Interpolate the configured estimator curve from the service's calibrated
 * BAT+ sample. The curve is an unloaded-cell approximation. */
static inline int battery_capacity_from_ocv(int cell_mv)
{
    const float voltage = cell_mv / 1000.0f;
    if (voltage >= default_battery_points[0].voltage) {
        return default_battery_points[0].capacity;
    }
    for (size_t i = 1; i < DEFAULT_POINTS_COUNT; ++i) {
        const battery_point_t low = default_battery_points[i];
        if (voltage >= low.voltage) {
            const battery_point_t high = default_battery_points[i - 1];
            const float fraction = (voltage - low.voltage) / (high.voltage - low.voltage);
            return low.capacity + (int)(fraction * (high.capacity - low.capacity) + 0.5f);
        }
    }
    return default_battery_points[DEFAULT_POINTS_COUNT - 1].capacity;
}
