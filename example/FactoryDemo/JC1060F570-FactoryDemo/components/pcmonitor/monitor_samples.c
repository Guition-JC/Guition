#include "monitor_samples.h"
#include "monitor_locale.h"

#include <math.h>
#include <string.h>

#define ARRAY_COUNT(array) (sizeof(array) / sizeof((array)[0]))

enum { SAMPLE_COUNT = 21, SAMPLE_INTERVAL_MS = 3000 };

/* Fixed series from prototype/samples.js, plus the Intel GPU variant. */
static const double cpu_load[SAMPLE_COUNT] = {
    42, 48, 46, 60, 56, 63, 72, 68, 78, 75, 82, NAN, 86, 80, 89, 86, 91, 88, 93, 96, 100,
};
static const double amd_load[SAMPLE_COUNT] = {
    28, 31, 42, 39, 44, 37, 52, 50, 45, 47, 56, NAN, 55, 58, 46, 42, 53, 45, 50, 43, 47,
};
static const double intel_load[SAMPLE_COUNT] = {
    450, 520, 520, 640, 600, 710, 900, 840, 920, 880, 1080, NAN, 1150, 1060, 1200, 1250, 1190, 1280, 1340, 1320, 1240,
};
static const double memory_load[SAMPLE_COUNT] = {
    60.8, 61.2, 61.4, 61.5, 61.6, 61.8, 62.1, 62.2, 62.5, 62.6, 62.8, NAN, 63, 63.2, 63.3, 63.6, 63.7, 63.8, 63.9, 64, 64.1,
};
static const double cpu_temperature[SAMPLE_COUNT] = {
    58, 58, 59, 60, 61, 61, 62, 63, 65, 66, 67, NAN, 69, 71, 72, 71, 70, 71, 70, 70, 69,
};
static const double cpu_fan[SAMPLE_COUNT] = {
    1300, 1300, 1350, 1400, 1450, 1500, 1550, 1670, 1750, 1800, 1900, NAN, 2000, 2150, 2280, 2500, 2500, 2450, 2420, 2400, 2400,
};
static const double network_rx[SAMPLE_COUNT] = {
    31, 28, 41, 49, 38, 70, 65, 51, 75, 82, 105, NAN, 70, 85, 99, 89, 101, 145, 127, 120, 125.5,
};
static const double network_tx[SAMPLE_COUNT] = {
    52, 60, 92, 88, 115, 82, 140, 165, 102, 130, 120, NAN, 140, 172, 280, 180, 120, 100, 80, 60, 64,
};

typedef enum {
    NORMAL,
    MISSING,
    CONNECTING,
    OFFLINE,
    OFFLINE_EMPTY,
    NIC_MISSING,
    CROWDED,
} SampleScenario;

static const char *const scenario_names[] = {
    [NORMAL] = "normal",
    [MISSING] = "missing",
    [CONNECTING] = "connecting",
    [OFFLINE] = "offline",
    [OFFLINE_EMPTY] = "offline-empty",
    [NIC_MISSING] = "nic-missing",
    [CROWDED] = "crowded",
};

typedef enum {
    CPU_LOAD,
    MEMORY_LOAD,
    AMD_LOAD,
    INTEL_LOAD,
    CPU_TCTL,
    CPU_CORE_0,
    CPU_CORE_1,
    CPU_CORE_2,
    CPU_FAN,
    CASE_FAN,
    AMD_EDGE,
    INTEL_PACKAGE,
    OTHER_COMPOSITE,
    OTHER_FAN,
    ETH_RX,
    ETH_TX,
    LONG_NIC_RX,
    LONG_NIC_TX,
    WLAN_RX,
    WLAN_TX,
    SERIES_COUNT,
} SampleSeries;

static MonitorPoint history[SERIES_COUNT][SAMPLE_COUNT];
static MonitorGpu gpus[2];
static MonitorDevice devices[4];
static MonitorInterface interfaces[5];
static MonitorMetric cpu_temperatures[4];
static MonitorMetric cpu_fans[2];
static MonitorMetric gpu_temperatures[2];
static MonitorMetric gpu_fan;
static MonitorMetric other_temperature;
static MonitorMetric other_fan;

static MonitorMetric missing_metric(const char *label)
{
    return (MonitorMetric){.label = label, .value = NAN};
}

static MonitorMetric make_metric(const char *label, SampleSeries series, const double *values,
                                 double multiplier, double offset, bool round_value)
{
    if (!values) return missing_metric(label);

    MonitorPoint *points = history[series];
    for (size_t i = 0; i < SAMPLE_COUNT; i++) {
        double value = values[i] * multiplier;
        points[i] = (MonitorPoint){
            .age_ms = (uint32_t)((SAMPLE_COUNT - 1 - i) * SAMPLE_INTERVAL_MS),
            .value = (round_value ? round(value) : value) + offset,
        };
    }
    return (MonitorMetric){
        .label = label,
        .value = points[SAMPLE_COUNT - 1].value,
        .history = { .points = points, .count = SAMPLE_COUNT },
    };
}

static void replace_last(MonitorMetric *metric, SampleSeries series, double value)
{
    history[series][SAMPLE_COUNT - 1].value = value;
    metric->value = value;
}

static void load_devices(bool empty, SampleScenario scenario)
{
    const double *temperature = empty ? NULL : cpu_temperature;
    const double *fan = empty ? NULL : cpu_fan;

    cpu_temperatures[0] = make_metric("Tctl", CPU_TCTL, temperature, 1, 0, false);
    cpu_fans[0] = make_metric("cpu_fan", CPU_FAN, fan, 1, 0, false);
    if (scenario == MISSING) {
        replace_last(&cpu_temperatures[0], CPU_TCTL, NAN);
        replace_last(&cpu_fans[0], CPU_FAN, 0);
    }

    const bool crowded = scenario == CROWDED;
    if (crowded) {
        cpu_temperatures[1] = make_metric("Core 0", CPU_CORE_0, temperature, 1, 1, false);
        cpu_temperatures[2] = make_metric("Core 1", CPU_CORE_1, temperature, 1, -1, false);
        cpu_temperatures[3] = make_metric("Core 2", CPU_CORE_2, temperature, 1, 3, false);
        cpu_fans[1] = make_metric("case_fan", CASE_FAN, fan, 0.65, 0, false);
    }
    devices[0] = (MonitorDevice){
        .id = "cpu", .name = "CPU",
        .temperatures = cpu_temperatures, .temperature_count = crowded ? 4 : 1,
        .fans = cpu_fans, .fan_count = crowded ? 2 : 1,
    };

    const double *gpu_temperature = scenario == MISSING ? NULL : temperature;
    gpu_temperatures[0] = make_metric("edge", AMD_EDGE, gpu_temperature, 0.9, 1, true);
    gpu_temperatures[1] = make_metric("package", INTEL_PACKAGE, gpu_temperature, 0.8, 0, true);
    gpu_fan = missing_metric(MONITOR_TR("RPM 探头", "RPM sensor"));
    for (size_t i = 0; i < ARRAY_COUNT(gpus); i++) {
        devices[i + 1] = (MonitorDevice){
            .id = "gpu", .name = "GPU", .gpu_id = gpus[i].id,
            .temperatures = &gpu_temperatures[i], .temperature_count = 1,
            .fans = &gpu_fan, .fan_count = 1,
        };
    }
    other_temperature = make_metric("Composite", OTHER_COMPOSITE, temperature, 0.55, 0, true);
    other_fan = make_metric("fan2", OTHER_FAN, fan, 0, 0, false);
    devices[3] = (MonitorDevice){
        .id = "other", .name = MONITOR_TR("其他探头", "Other sensors"),
        .temperatures = &other_temperature, .temperature_count = 1,
        .fans = &other_fan, .fan_count = 1,
    };
}

static void load_interfaces(bool empty, SampleScenario scenario)
{
    const double *rx = empty ? NULL : network_rx;
    const double *tx = empty ? NULL : network_tx;
    const bool nic_missing = scenario == NIC_MISSING;

    interfaces[0] = (MonitorInterface){
        .id = "eth0", .name = "eth0", .available = true,
        .receive = make_metric(MONITOR_TR("接收", "RX"), ETH_RX, rx, 1e6, 0, false),
        .send = make_metric(MONITOR_TR("发送", "TX"), ETH_TX, tx, 1e3, 0, false),
        .total_receive = empty ? NAN : 28.62e9, .total_send = empty ? NAN : 1.08e9,
    };
    interfaces[1] = (MonitorInterface){
        .id = MONITOR_SAMPLE_LONG_NIC, .name = MONITOR_SAMPLE_LONG_NIC, .available = !nic_missing,
        .receive = make_metric(MONITOR_TR("接收", "RX"), LONG_NIC_RX, nic_missing ? NULL : tx, 2e4, 0, false),
        .send = make_metric(MONITOR_TR("发送", "TX"), LONG_NIC_TX, nic_missing ? NULL : rx, 800, 0, false),
        .total_receive = empty || nic_missing ? NAN : 2.54e9,
        .total_send = empty || nic_missing ? NAN : 603e6,
    };
    interfaces[2] = (MonitorInterface){
        .id = "wlan0", .name = "wlan0", .available = true,
        .receive = make_metric(MONITOR_TR("接收", "RX"), WLAN_RX, tx, 900, 0, false),
        .send = make_metric(MONITOR_TR("发送", "TX"), WLAN_TX, rx, 450, 0, false),
        .total_receive = empty ? NAN : 1.24e9, .total_send = empty ? NAN : 325e6,
    };
    if (scenario == CROWDED) {
        interfaces[3] = interfaces[0];
        interfaces[3].id = interfaces[3].name = "eth1";
        interfaces[4] = interfaces[2];
        interfaces[4].id = interfaces[4].name = "eth2";
    }
}

bool monitor_samples_load(const char *scenario, MonitorSnapshot *snapshot)
{
    size_t index = NORMAL;
    if (scenario) {
        while (index < ARRAY_COUNT(scenario_names) && strcmp(scenario_names[index], scenario) != 0) index++;
    }
    if (!snapshot || index == ARRAY_COUNT(scenario_names)) return false;

    const SampleScenario selected = (SampleScenario)index;
    const bool empty = selected == CONNECTING || selected == OFFLINE_EMPTY;
    const bool offline = selected == OFFLINE || selected == OFFLINE_EMPTY;
    MonitorMetric cpu = make_metric("CPU", CPU_LOAD, empty ? NULL : cpu_load, 1, 0, false);
    gpus[0] = (MonitorGpu){
        .id = "amd0", .name = "amd0",
        .load = make_metric("GPU", AMD_LOAD, empty ? NULL : amd_load, 1, 0, false),
    };
    gpus[1] = (MonitorGpu){
        .id = "intel0", .name = "intel0", .frequency = true,
        .load = make_metric("GPU", INTEL_LOAD, empty ? NULL : intel_load, 1, 0, false),
    };
    if (selected == MISSING) {
        replace_last(&cpu, CPU_LOAD, 0);
        replace_last(&gpus[0].load, AMD_LOAD, NAN);
        replace_last(&gpus[1].load, INTEL_LOAD, NAN);
    }

    load_devices(empty, selected);
    load_interfaces(empty, selected);
    *snapshot = (MonitorSnapshot){
        .hostname = "monitor-01",
        .connection = selected == CONNECTING ? MONITOR_CONNECTING : offline ? MONITOR_OFFLINE : MONITOR_ONLINE,
        .updated_at = empty ? NULL : "10:00:06",
        .cpu = cpu,
        .memory = make_metric(MONITOR_TR("内存", "Memory"), MEMORY_LOAD, empty ? NULL : memory_load, 1, 0, false),
        .gpus = gpus, .gpu_count = ARRAY_COUNT(gpus),
        .devices = devices, .device_count = ARRAY_COUNT(devices),
        .interfaces = interfaces, .interface_count = selected == CROWDED ? ARRAY_COUNT(interfaces) : 3,
    };
    return true;
}
