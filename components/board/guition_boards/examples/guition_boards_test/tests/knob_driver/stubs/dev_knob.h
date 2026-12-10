#pragma once
#include "iot_knob.h"
typedef struct { knob_handle_t knob_handle; } dev_knob_handles_t;
typedef struct { const char *name; const char *sub_type; bool use_rtc; knob_config_t knob_config; } dev_knob_config_t;
