#include "pcmonitor_service.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "nvs.h"

static SemaphoreHandle_t s_lock;
static bool s_active;
static bool s_busy;
static bool s_cancelled;
static uint32_t s_job_id;
static uint32_t s_next_job;
static esp_err_t s_result;
static pcmonitor_config_t s_saved;
static pcmonitor_config_t s_pending;

static bool normalize_server_url(char *url, size_t capacity) {
  if (!url || !capacity || !memchr(url, 0, capacity))
    return false;
  char *start = url;
  while (isspace((unsigned char)*start))
    ++start;
  size_t length = strlen(start);
  while (length && isspace((unsigned char)start[length - 1]))
    --length;
  memmove(url, start, length);
  url[length] = 0;
  if (!length)
    return false;

  char completed[256];
  int written;
  if (!strncmp(url, "http://", 7) || !strncmp(url, "https://", 8)) {
    const char *host = url + (url[4] == 's' ? 8 : 7);
    const char *path = strchr(host, '/');
    /* An explicit scheme keeps its HTTP(S) default port and any supplied path. */
    written = snprintf(completed, sizeof(completed), "%s%s", url,
                       !path ? "/api/4" : !strcmp(path, "/") ? "api/4" : "");
  } else {
    size_t host_length = strcspn(url, ":/");
    char host[INET_ADDRSTRLEN], canonical[INET_ADDRSTRLEN];
    struct in_addr address;
    if (!host_length || host_length >= sizeof(host))
      return false;
    memcpy(host, url, host_length);
    host[host_length] = 0;
    if (inet_pton(AF_INET, host, &address) != 1 ||
        !inet_ntop(AF_INET, &address, canonical, sizeof(canonical)) ||
        strcmp(host, canonical))
      return false;
    const char *path = url + host_length;
    unsigned long port = 61208;
    if (*path == ':') {
      const char *digits = ++path;
      while (isdigit((unsigned char)*path))
        ++path;
      if (path == digits || path - digits > 5 || (*path && *path != '/'))
        return false;
      port = strtoul(digits, NULL, 10);
      if (!port || port > 65535)
        return false;
    }
    written = snprintf(completed, sizeof(completed), "http://%s:%lu%s", host,
                       port, !*path || !strcmp(path, "/") ? "/api/4" : path);
  }
  if (written < 0 || (size_t)written >= sizeof(completed) ||
      (size_t)written >= capacity)
    return false;
  if (written && completed[written - 1] == '/')
    completed[--written] = 0;
  memcpy(url, completed, (size_t)written + 1);
  return true;
}
static bool valid_server(const pcmonitor_config_t *c) {
  if (!c || !memchr(c->base_url, 0, sizeof(c->base_url)) ||
      !memchr(c->username, 0, sizeof(c->username)) ||
      !memchr(c->password, 0, sizeof(c->password)))
    return false;
  const char *host;
  if (!strncmp(c->base_url, "http://", 7))
    host = c->base_url + 7;
  else if (!strncmp(c->base_url, "https://", 8))
    host = c->base_url + 8;
  else
    return false;
  const char *path = strchr(host, '/');
  if (!path || path == host || strchr(host, '@') || strchr(host, '?') ||
      strchr(host, '#') || strchr(host, ' ') || strchr(host, '\r') ||
      strchr(host, '\n'))
    return false;
  if ((!strncmp(host, "0.0.0.0", 7) && (host[7] == ':' || host[7] == '/')) ||
      (!strncmp(host, "localhost", 9) && (host[9] == ':' || host[9] == '/')))
    return false;
  size_t n = strlen(c->base_url);
  if (n && c->base_url[n - 1] == '/')
    --n;
  return n >= 6 && !memcmp(c->base_url + n - 6, "/api/4", 6) &&
         (!*c->password || *c->username);
}

bool pcmonitor_config_normalize(pcmonitor_config_t *config)
{
    return config &&
           normalize_server_url(config->base_url, sizeof(config->base_url)) &&
           valid_server(config);
}

static esp_err_t save_config(const pcmonitor_config_t *config)
{
    nvs_handle_t handle;
    esp_err_t result = nvs_open("glances", NVS_READWRITE, &handle);
    if (result == ESP_OK) {
        result = nvs_set_blob(handle, "server", config, sizeof(*config));
        if (result == ESP_OK) {
            result = nvs_commit(handle);
        }
        nvs_close(handle);
    }
    return result;
}

bool pcmonitor_service_read_saved_config(pcmonitor_config_t *config)
{
    if (!config) {
        return false;
    }
    memset(config, 0, sizeof(*config));
    nvs_handle_t handle;
    size_t size = sizeof(*config);
    if (nvs_open("glances", NVS_READONLY, &handle) != ESP_OK) {
        return false;
    }
    const esp_err_t result = nvs_get_blob(handle, "server", config, &size);
    nvs_close(handle);
    if (result != ESP_OK || size != sizeof(*config) || !pcmonitor_config_normalize(config)) {
        memset(config, 0, sizeof(*config));
        return false;
    }
    return true;
}

bool pcmonitor_service_station_ready(void)
{
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip = {0};
    return netif && esp_netif_is_netif_up(netif) &&
           esp_netif_get_ip_info(netif, &ip) == ESP_OK && ip.ip.addr;
}

static esp_err_t probe(const pcmonitor_config_t *config)
{
    if (!strncmp(config->base_url, "https://", 8) && time(NULL) < 1704067200) {
        return ESP_ERR_INVALID_STATE;
    }

    char url[sizeof(config->base_url) + sizeof("/cpu")];
    snprintf(url, sizeof(url), "%s/cpu", config->base_url);
    esp_http_client_config_t options = {
        .url = url,
        .timeout_ms = 5000,
        .disable_auto_redirect = true,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .username = *config->username ? config->username : NULL,
        .password = *config->username ? config->password : NULL,
        .auth_type = *config->username ? HTTP_AUTH_TYPE_BASIC : HTTP_AUTH_TYPE_NONE,
    };
    esp_http_client_handle_t http = esp_http_client_init(&options);
    if (!http) {
        return ESP_ERR_NO_MEM;
    }
    char *body = malloc(4096);
    esp_err_t result = body ? esp_http_client_open(http, 0) : ESP_ERR_NO_MEM;
    if (result == ESP_OK) {
        esp_http_client_fetch_headers(http);
        const int status = esp_http_client_get_status_code(http);
        if (status == 401 || status == 403) {
            result = ESP_ERR_INVALID_RESPONSE;
        } else if (status != 200) {
            result = ESP_FAIL;
        } else {
            const int received = esp_http_client_read_response(http, body, 4095);
            result = ESP_FAIL;
            if (received > 0 && esp_http_client_is_complete_data_received(http)) {
                body[received] = '\0';
                cJSON *root = cJSON_ParseWithOpts(body, NULL, true);
                const cJSON *total = cJSON_GetObjectItemCaseSensitive(root, "total");
                if (cJSON_IsNumber(total) && isfinite(total->valuedouble)) {
                    result = ESP_OK;
                }
                cJSON_Delete(root);
            }
        }
        esp_http_client_close(http);
    }
    esp_http_client_cleanup(http);
    free(body);
    return result;
}

static void test_config(void *argument)
{
    (void)argument;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    pcmonitor_config_t config = s_pending;
    memset(&s_pending, 0, sizeof(s_pending));
    xSemaphoreGive(s_lock);

    esp_err_t result = probe(&config);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_cancelled || !s_active) {
        result = ESP_ERR_INVALID_STATE;
    } else if (result == ESP_OK) {
        result = save_config(&config);
        if (result == ESP_OK) {
            s_saved = config;
        }
    }
    memset(&config, 0, sizeof(config));
    s_result = result;
    s_busy = false;
    xSemaphoreGive(s_lock);
    vTaskDelete(NULL);
}

esp_err_t pcmonitor_service_start(void)
{
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
        if (!s_lock) {
            return ESP_ERR_NO_MEM;
        }
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_busy || s_active) {
        xSemaphoreGive(s_lock);
        return ESP_ERR_INVALID_STATE;
    }
    pcmonitor_service_read_saved_config(&s_saved);
    s_active = true;
    s_job_id = 0;
    s_result = ESP_ERR_NOT_FOUND;
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

bool pcmonitor_service_prepare_close(void)
{
    if (!s_lock) {
        return true;
    }
    if (xSemaphoreTake(s_lock, 0) != pdTRUE) {
        return false;
    }
    s_active = false;
    s_cancelled = true;
    const bool complete = !s_busy;
    if (complete) {
        memset(&s_saved, 0, sizeof(s_saved));
    }
    xSemaphoreGive(s_lock);
    return complete;
}

bool pcmonitor_service_configured(void)
{
    if (!s_lock || xSemaphoreTake(s_lock, 0) != pdTRUE) {
        return false;
    }
    const bool configured = s_active && *s_saved.base_url;
    xSemaphoreGive(s_lock);
    return configured;
}

bool pcmonitor_service_get_config(pcmonitor_config_t *config)
{
    if (!config || !s_lock || xSemaphoreTake(s_lock, 0) != pdTRUE) {
        return false;
    }
    const bool configured = s_active && *s_saved.base_url;
    if (configured) {
        *config = s_saved;
    }
    xSemaphoreGive(s_lock);
    return configured;
}

esp_err_t pcmonitor_service_submit(const pcmonitor_config_t *config, uint32_t *job_id)
{
    if (!config || !job_id) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_lock || !pcmonitor_service_station_ready() ||
        xSemaphoreTake(s_lock, 0) != pdTRUE) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!s_active || s_busy) {
        xSemaphoreGive(s_lock);
        return ESP_ERR_INVALID_STATE;
    }
    s_pending = *config;
    if (!pcmonitor_config_normalize(&s_pending)) {
        memset(&s_pending, 0, sizeof(s_pending));
        xSemaphoreGive(s_lock);
        return ESP_ERR_INVALID_ARG;
    }

    if (xTaskCreate(test_config, "pcmonitor-test", 6144, NULL, 4, NULL) != pdPASS) {
        memset(&s_pending, 0, sizeof(s_pending));
        xSemaphoreGive(s_lock);
        return ESP_ERR_NO_MEM;
    }
    if (++s_next_job == 0) {
        ++s_next_job;
    }
    s_job_id = s_next_job;
    *job_id = s_job_id;
    s_result = ESP_ERR_NOT_FINISHED;
    s_cancelled = false;
    s_busy = true;
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

void pcmonitor_service_cancel(uint32_t job_id)
{
    if (!s_lock) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_busy && s_job_id == job_id) {
        s_cancelled = true;
    }
    xSemaphoreGive(s_lock);
}

void pcmonitor_service_status(uint32_t *job_id, bool *busy, esp_err_t *result)
{
    if (!s_lock) {
        *job_id = 0;
        *busy = false;
        *result = ESP_ERR_NOT_FOUND;
        return;
    }
    if (xSemaphoreTake(s_lock, 0) != pdTRUE) {
        *job_id = 0;
        *busy = true;
        *result = ESP_ERR_NOT_FINISHED;
        return;
    }
    *job_id = s_job_id;
    *busy = s_busy;
    *result = s_result;
    xSemaphoreGive(s_lock);
}
