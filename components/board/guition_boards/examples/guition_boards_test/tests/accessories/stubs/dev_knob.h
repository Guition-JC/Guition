#pragma once
#include "esp_err.h"
typedef void *knob_handle_t;
typedef void (*knob_cb_t)(void *, void *);
typedef enum {KNOB_LEFT, KNOB_RIGHT} knob_event_t;
typedef struct { knob_handle_t knob_handle; } dev_knob_handles_t;
esp_err_t iot_knob_register_cb(knob_handle_t,knob_event_t,knob_cb_t,void *);
esp_err_t iot_knob_unregister_cb(knob_handle_t,knob_event_t);
