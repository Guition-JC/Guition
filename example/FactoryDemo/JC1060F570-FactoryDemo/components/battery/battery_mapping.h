#pragma once

#include "battery_supply_mode.h"

// GPIO57 endpoints measured on JC1060F570C. The discharge pair uses full brightness.
static inline int battery_capacity_from_pin(int pin_mv, battery_supply_mode_t mode, int *estimate_mv)
{
    const int external = mode == BATTERY_SUPPLY_EXTERNAL;
    const int empty = external ? 1300 : 1260;
    const int span = (external ? 1630 : 1570) - empty;
    const int empty_b_mv = external ? 3230 : 3370;
    int offset = pin_mv - empty;
    if (offset < 0) {
        offset = 0;
    } else if (offset > span) {
        offset = span;
    }
    *estimate_mv = empty_b_mv + (offset * (4120 - empty_b_mv) + span / 2) / span;
    return (offset * 100 + span / 2) / span;
}

/* The endpoints have already been checked for range and ordering. */
static inline int battery_capacity_from_endpoints(int cell_mv, int minimum_mv, int maximum_mv)
{
    if (cell_mv <= minimum_mv) {
        return 0;
    }
    if (cell_mv >= maximum_mv) {
        return 100;
    }
    const int span = maximum_mv - minimum_mv;
    return ((cell_mv - minimum_mv) * 100 + span / 2) / span;
}
