#ifndef MONITOR_UI_H
#define MONITOR_UI_H

#include "lvgl.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    MONITOR_CONNECTING,
    MONITOR_ONLINE,
    MONITOR_OFFLINE,
} MonitorConnection;

typedef enum {
    MONITOR_OVERVIEW,
    MONITOR_COOLING,
    MONITOR_NETWORK,
} MonitorPage;

typedef enum {
    MONITOR_SELECT_GPU,
    MONITOR_SELECT_DEVICE,
    MONITOR_SELECT_INTERFACE,
} MonitorSelection;

typedef struct {
    uint32_t age_ms;
    double value;
} MonitorPoint;

/* Oldest first, with NAN at a missing sample. Age is relative to the snapshot. */
typedef struct {
    const MonitorPoint *points;
    size_t count;
} MonitorSeries;

typedef struct {
    const char *label;
    double value; /* NAN for an unavailable metric. */
    MonitorSeries history;
} MonitorMetric;

typedef struct {
    const char *id;
    const char *name;
    MonitorMetric load;
    bool frequency; /* MHz when true, percent otherwise. */
} MonitorGpu;

typedef struct {
    const char *id;
    const char *name;
    const char *gpu_id; /* NULL for independent devices. */
    const MonitorMetric *temperatures; /* °C */
    size_t temperature_count;
    const MonitorMetric *fans; /* RPM */
    size_t fan_count;
} MonitorDevice;

typedef struct {
    const char *id;
    const char *name;
    bool available;
    MonitorMetric receive; /* B/s */
    MonitorMetric send; /* B/s */
    double total_receive; /* B */
    double total_send; /* B */
} MonitorInterface;

typedef struct {
    const char *hostname;
    MonitorConnection connection;
    const char *updated_at; /* HH:mm:ss, or NULL before the first successful update. */
    MonitorMetric cpu;
    MonitorMetric memory;
    const MonitorGpu *gpus;
    size_t gpu_count;
    const MonitorDevice *devices;
    size_t device_count;
    const MonitorInterface *interfaces;
    size_t interface_count;
} MonitorSnapshot;

typedef struct MonitorUi MonitorUi;
typedef void (*MonitorSelectionChanged)(MonitorSelection kind, const char *id, void *context);

/* Call all functions on the LVGL thread, with an 800x480 or 1024x600 screen. */
/* Set language and text font for subsequent full dashboards. */
void monitor_ui_set_style(bool chinese, const lv_font_t *text);
MonitorUi *monitor_ui_create(lv_obj_t *screen, MonitorSelectionChanged on_selection, void *context);
/* Create the desktop dashboard with its first snapshot in a single render. */
MonitorUi *monitor_ui_create_with_snapshot(lv_obj_t *screen, const MonitorSnapshot *snapshot);
/* The standby dashboard renders a read-only overview over the full screen. */
MonitorUi *monitor_ui_create_standby(lv_obj_t *screen, bool chinese, const lv_font_t *text);
void monitor_ui_destroy(MonitorUi *ui);

/* Snapshot fields are copied. Referenced arrays and strings must remain valid and
 * immutable until the next submission or until the UI is destroyed. */
void monitor_ui_set_snapshot(MonitorUi *ui, const MonitorSnapshot *snapshot);
void monitor_ui_show(MonitorUi *ui, MonitorPage page);

/* Set a selection by stable ID. Only user-initiated changes emit the callback.
 * The callback's ID is borrowed for the duration of that call. */
bool monitor_ui_select(MonitorUi *ui, MonitorSelection kind, const char *id);
void monitor_ui_dismiss_picker(MonitorUi *ui);

#endif
