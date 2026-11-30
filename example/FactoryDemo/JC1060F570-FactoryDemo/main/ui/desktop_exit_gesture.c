#include "desktop_exit_gesture.h"

#include <stdlib.h>

/** @brief Exit-zone width is a panel percentage; height and swipe distance are pixels. */
#define DESKTOP_EXIT_FOCUS_WIDTH_PERCENT 100U
#define DESKTOP_EXIT_FOCUS_HEIGHT_PX 10U
#define DESKTOP_EXIT_UP_DISTANCE_PX 60U

void desktop_exit_gesture_init(desktop_exit_gesture_t *gesture,
                              uint16_t screen_width, uint16_t screen_height)
{
    if (gesture == NULL) {
        return;
    }

    const uint16_t focus_width =
        (uint16_t)(((uint32_t)screen_width * DESKTOP_EXIT_FOCUS_WIDTH_PERCENT) / 100U);
    const uint16_t focus_height = DESKTOP_EXIT_FOCUS_HEIGHT_PX;

    *gesture = (desktop_exit_gesture_t){
        .screen_width = screen_width,
        .screen_height = screen_height,
        .focus_x = (uint16_t)((screen_width - focus_width) / 2U),
        .focus_y = (uint16_t)(screen_height - focus_height),
        .focus_width = focus_width,
        .focus_height = focus_height,
    };
}

bool desktop_exit_gesture_begin(desktop_exit_gesture_t *gesture, uint16_t x, uint16_t y)
{
    if (gesture == NULL) {
        return false;
    }

    const uint32_t focus_right = (uint32_t)gesture->focus_x + gesture->focus_width;
    const uint32_t focus_bottom = (uint32_t)gesture->focus_y + gesture->focus_height;
    gesture->tracking = x >= gesture->focus_x && x < focus_right &&
                        y >= gesture->focus_y && y < focus_bottom;
    gesture->start_x = x;
    gesture->start_y = y;
    return gesture->tracking;
}

desktop_exit_gesture_action_t desktop_exit_gesture_update(desktop_exit_gesture_t *gesture,
                                                        uint16_t x, uint16_t y)
{
    if (gesture == NULL || !gesture->tracking) {
        return DESKTOP_EXIT_GESTURE_NONE;
    }

    /** Require at least 60 pixels upward, exceeding the horizontal travel threshold. */
    const uint32_t up_distance = gesture->start_y > y ? (uint32_t)(gesture->start_y - y) : 0U;
    const uint32_t horizontal_distance = (uint32_t)abs((int)x - (int)gesture->start_x);
    if (up_distance >= DESKTOP_EXIT_UP_DISTANCE_PX &&
        up_distance > horizontal_distance + horizontal_distance / 2U) {
        return DESKTOP_EXIT_GESTURE_EXIT;
    }

    return DESKTOP_EXIT_GESTURE_NONE;
}

void desktop_exit_gesture_end(desktop_exit_gesture_t *gesture)
{
    if (gesture == NULL) {
        return;
    }
    gesture->tracking = false;
}
