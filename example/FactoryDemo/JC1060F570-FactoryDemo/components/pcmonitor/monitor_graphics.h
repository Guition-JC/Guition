#ifndef MONITOR_GRAPHICS_H
#define MONITOR_GRAPHICS_H

#include "monitor_ui.h"

/* Attach a drawing to an existing transparent object. The dial is 164×148 px. */
void monitor_draw_bezel(lv_obj_t *obj);
void monitor_draw_dial(lv_obj_t *obj, double value);

/* The point buffer remains borrowed until the object is deleted. */
void monitor_draw_plot(lv_obj_t *obj, const MonitorSeries *series,
                       double minimum, double maximum, double divisor,
                       uint32_t color, bool dashed);

#endif
