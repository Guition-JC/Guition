#ifndef MONITOR_SAMPLES_H
#define MONITOR_SAMPLES_H

#include "monitor_ui.h"

#define MONITOR_SAMPLE_LONG_NIC "vEthernet (Hyper-V Virtual Switch)"

/* A null scenario selects normal. The snapshot borrows sample storage until
 * the next successful load. An unsupported name returns false. */
bool monitor_samples_load(const char *scenario, MonitorSnapshot *snapshot);

#endif
