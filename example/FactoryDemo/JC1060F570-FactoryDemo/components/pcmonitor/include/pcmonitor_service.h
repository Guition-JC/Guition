#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

typedef struct {
    char base_url[256];
    char username[64];
    char password[128];
} pcmonitor_config_t;

/* On-disk configuration uses this structure in NVS namespace glances, key server. */
bool pcmonitor_config_normalize(pcmonitor_config_t *config);
/* Read the saved server without starting the configuration service. */
bool pcmonitor_service_read_saved_config(pcmonitor_config_t *config);
bool pcmonitor_service_station_ready(void);

/* Starts/stops the configuration service for the active desktop app. */
esp_err_t pcmonitor_service_start(void);
bool pcmonitor_service_prepare_close(void);

bool pcmonitor_service_configured(void);
bool pcmonitor_service_get_config(pcmonitor_config_t *config);
esp_err_t pcmonitor_service_submit(const pcmonitor_config_t *config, uint32_t *job_id);
void pcmonitor_service_cancel(uint32_t job_id);
void pcmonitor_service_status(uint32_t *job_id, bool *busy, esp_err_t *result);
