#pragma once

#include "esp_adc/adc_cali.h"

/* S31 calibration depends on the channel's comparator polarity. The estimator
 * has the sampled channel in its context at the conversion call site. */
#define adc_cali_raw_to_voltage(handle, raw, voltage) \
    adc_cali_chan_raw_to_voltage((handle), ctx->adc_channel, (raw), (voltage))
