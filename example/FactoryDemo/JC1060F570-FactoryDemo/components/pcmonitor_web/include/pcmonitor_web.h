/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"
#include "esp_http_server.h"

#define PCMONITOR_WEB_URL_CAPACITY 72
#define PCMONITOR_WEB_ROUTE_COUNT 4

void pcmonitor_web_init(void);
esp_err_t pcmonitor_web_register(httpd_handle_t server);

/** Open a configuration session at the current system Wi-Fi IPv4 address. */
esp_err_t pcmonitor_web_begin(const char *ipv4, char *url, size_t url_size);
bool pcmonitor_web_active(void);
void pcmonitor_web_end(void);
