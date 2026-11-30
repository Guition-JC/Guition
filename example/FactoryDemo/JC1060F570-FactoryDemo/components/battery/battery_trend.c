#include "battery_trend.h"

#include <string.h>

static int median3(int a, int b, int c)
{
    if (a > b) {
        int tmp = a;
        a = b;
        b = tmp;
    }
    if (c < a) {
        return a;
    }
    return c < b ? c : b;
}

bool battery_trend_push(battery_trend_t *window, int mv, int minimum_rise_mv, int *rise_mv)
{
    int *samples = window->mv;
    if (window->count == BATTERY_TREND_SAMPLES) {
        memmove(samples, samples + 1, (BATTERY_TREND_SAMPLES - 1) * sizeof(*samples));
    } else {
        ++window->count;
    }
    samples[window->count - 1] = mv;
    *rise_mv = 0;
    if (window->count < BATTERY_TREND_SAMPLES) {
        return false;
    }

    const unsigned end = window->count - 1;
    *rise_mv = median3(samples[end - 2], samples[end - 1], samples[end])
               - median3(samples[0], samples[1], samples[2]);
    int direction = 0;
    for (unsigned i = 1; i <= end; ++i) {
        direction += (samples[i] > samples[i - 1]) - (samples[i] < samples[i - 1]);
    }
    return direction > 0 && *rise_mv >= minimum_rise_mv;
}

static bool plateau_level(const int *samples, int tolerance, int *mv)
{
    *mv = median3(samples[0], samples[1], samples[2]);
    for (unsigned i = 0; i < 3; ++i) {
        if (samples[i] < *mv - tolerance || samples[i] > *mv + tolerance) {
            return false;
        }
    }
    return true;
}

void battery_supply_update(battery_supply_t *supply, int cell_mv, battery_supply_mode_t evidence,
                           int min_step_mv)
{
    int *samples = supply->samples;
    const unsigned size = sizeof(supply->samples) / sizeof(samples[0]);
    if (supply->count == size) {
        memmove(samples, samples + 1, (size - 1) * sizeof(samples[0]));
    } else {
        ++supply->count;
    }
    samples[supply->count - 1] = cell_mv;
    if (evidence != BATTERY_SUPPLY_UNKNOWN) {
        if (supply->mode != evidence) {
            samples[0] = cell_mv;
            supply->count = 1;
            supply->mode = evidence;
        }
        return;
    }
    if (supply->count < 6) {
        return;
    }

    const unsigned top = supply->count - 3;
    // The plateau noise band must remain small compared with the mode-switch step.
    const int tolerance = min_step_mv / 4 < 5 ? min_step_mv / 4 : 5;
    int after;
    if (!plateau_level(&samples[top], tolerance, &after)) {
        return;
    }
    for (unsigned i = top; i >= 3; --i) {
        int before;
        if (!plateau_level(&samples[i - 3], tolerance, &before)) {
            continue;
        }
        const int change = after - before;
        const int direction = change > 0 ? 1 : -1;
        const unsigned end = i + 2 < top ? i + 2 : top;
        if (direction * change >= min_step_mv && direction * (samples[i] - before) > tolerance &&
            direction * (samples[end] - before) >= (min_step_mv + 1) / 2) {
            supply->mode = direction > 0 ? BATTERY_SUPPLY_EXTERNAL : BATTERY_SUPPLY_BATTERY;
            memmove(samples, samples + top, 3 * sizeof(samples[0]));
            supply->count = 3;
            return;
        }
    }
}

int battery_supply_ocv(int cell_mv, battery_supply_mode_t mode, int charge_bias_mv, int load_sag_mv,
                       int empty_mv, int full_mv)
{
    if (mode == BATTERY_SUPPLY_UNKNOWN || cell_mv <= empty_mv || cell_mv >= full_mv) {
        return cell_mv;
    }
    // Limit each correction near the endpoints so compensated voltage moves
    // continuously to both curve limits without prematurely reaching either one.
    const int above_empty = cell_mv - empty_mv;
    const int below_full = full_mv - cell_mv;
    if (mode == BATTERY_SUPPLY_EXTERNAL) {
        int bias = below_full < charge_bias_mv ? below_full : charge_bias_mv;
        if (bias > above_empty / 2) {
            bias = above_empty / 2;
        }
        return cell_mv - bias;
    }
    if (mode == BATTERY_SUPPLY_BATTERY) {
        int sag = above_empty < load_sag_mv ? above_empty : load_sag_mv;
        if (sag > below_full / 2) {
            sag = below_full / 2;
        }
        return cell_mv + sag;
    }
    return cell_mv;
}

void battery_level_update(battery_level_t *level, int target, int64_t now_ms)
{
    if (!level->initialized) {
        level->percent = target;
        level->initialized = true;
    }
    const int direction = (target > level->percent) - (target < level->percent);
    if (direction != level->direction) {
        // Give supply detection time to confirm both plug-in and unplug steps.
        level->direction = direction;
        level->direction_since_ms = now_ms;
    } else if (direction && now_ms - level->direction_since_ms >= BATTERY_SAMPLE_PERIOD_MS * BATTERY_TREND_SAMPLES) {
        level->percent += direction;
        if (level->percent == target) {
            level->direction = 0;
        }
    }
}
