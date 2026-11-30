/* SPDX-License-Identifier: GPL-2.0-only */
#include "pcmonitor_web.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "desktop_language.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "lwip/sockets.h"
#include "pcmonitor_service.h"

#define SESSION_TIMEOUT_US (5 * 60 * 1000000LL)
#define SAVED_GRACE_US (3 * 1000000LL)
#define TOKEN_BYTES 16
#define SESSION_HEADER "X-PCMonitor-Session"
#define BODY_CAPACITY 3072

extern const char pcmonitor_html_start[] asm("_binary_pcmonitor_html_start");
extern const char pcmonitor_html_end[] asm("_binary_pcmonitor_html_end");

typedef struct {
    char token[2 * TOKEN_BYTES + 1];
    int64_t expires_at;
    int64_t saved_until;
    uint32_t job;
} web_session_t;

static web_session_t s_session;
static StaticSemaphore_t s_lock_storage;
static SemaphoreHandle_t s_lock;

void pcmonitor_web_init(void)
{
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutexStatic(&s_lock_storage);
    }
}

static bool take_lock(void)
{
    return s_lock != NULL && xSemaphoreTake(s_lock, pdMS_TO_TICKS(25)) == pdTRUE;
}

static void end_locked(void)
{
    if (s_session.job != 0 && s_session.saved_until == 0) {
        pcmonitor_service_cancel(s_session.job);
    }
    memset(&s_session, 0, sizeof(s_session));
}

static const char *result_locked(void)
{
    if (s_session.saved_until != 0) {
        return "saved";
    }
    uint32_t job = 0;
    bool busy = false;
    esp_err_t result = ESP_ERR_NOT_FOUND;
    pcmonitor_service_status(&job, &busy, &result);
    if (s_session.job == 0 || s_session.job != job) {
        return "idle";
    }
    if (busy) {
        return "testing";
    }
    if (result == ESP_OK) {
        s_session.saved_until = esp_timer_get_time() + SAVED_GRACE_US;
        return "saved";
    }
    if (result == ESP_ERR_INVALID_RESPONSE) {
        return "auth";
    }
    if (result == ESP_ERR_INVALID_ARG) {
        return "invalid";
    }
    if (result == ESP_ERR_INVALID_STATE) {
        return "offline";
    }
    return "failed";
}

static bool active_locked(void)
{
    if (s_session.expires_at == 0) {
        return false;
    }
    result_locked();
    const int64_t deadline = s_session.saved_until != 0 ? s_session.saved_until
                                                       : s_session.expires_at;
    if (esp_timer_get_time() < deadline) {
        return true;
    }
    end_locked();
    return false;
}

esp_err_t pcmonitor_web_begin(const char *ipv4, char *url, size_t url_size)
{
    struct in_addr address;
    if (ipv4 == NULL || inet_pton(AF_INET, ipv4, &address) != 1 || address.s_addr == 0 ||
            url == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    web_session_t session = {.expires_at = esp_timer_get_time() + SESSION_TIMEOUT_US};
    uint8_t random[TOKEN_BYTES];
    const char *hex = "0123456789abcdef";
    esp_fill_random(random, sizeof(random));
    for (size_t i = 0; i < sizeof(random); ++i) {
        session.token[2 * i] = hex[random[i] >> 4];
        session.token[2 * i + 1] = hex[random[i] & 0x0f];
    }

    const int count = snprintf(url, url_size, "http://%s/pcmonitor#%s", ipv4, session.token);
    if (count < 0 || (size_t)count >= url_size) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (!take_lock()) {
        return ESP_ERR_INVALID_STATE;
    }
    end_locked();
    s_session = session;
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

bool pcmonitor_web_active(void)
{
    if (s_lock == NULL) {
        return false;
    }
    if (!take_lock()) {
        return true;
    }
    const bool active = active_locked();
    xSemaphoreGive(s_lock);
    return active;
}

void pcmonitor_web_end(void)
{
    if (s_lock != NULL && xSemaphoreTake(s_lock, portMAX_DELAY) == pdTRUE) {
        end_locked();
        xSemaphoreGive(s_lock);
    }
}

static esp_err_t send_json(httpd_req_t *request, const char *status, const char *body)
{
    httpd_resp_set_status(request, status);
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_sendstr(request, body);
}

static esp_err_t send_expired(httpd_req_t *request)
{
    return send_json(request, "403 Forbidden", "{\"ok\":false,\"code\":\"expired\"}");
}

static bool authorized_locked(httpd_req_t *request)
{
    char token[sizeof(s_session.token)];
    if (httpd_req_get_hdr_value_len(request, SESSION_HEADER) != sizeof(token) - 1 ||
            httpd_req_get_hdr_value_str(request, SESSION_HEADER, token, sizeof(token)) != ESP_OK ||
            !active_locked()) {
        return false;
    }
    unsigned diff = 0;
    for (size_t i = 0; i < sizeof(token) - 1; ++i) {
        diff |= (unsigned char)token[i] ^ (unsigned char)s_session.token[i];
    }
    return diff == 0;
}

static esp_err_t page_handler(httpd_req_t *request)
{
    httpd_resp_set_type(request, "text/html; charset=utf-8");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "Referrer-Policy", "no-referrer");
    httpd_resp_set_hdr(request, "Content-Security-Policy",
                       "default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; "
                       "connect-src 'self'; form-action 'none'; frame-ancestors 'none'");
    return httpd_resp_send(request, pcmonitor_html_start, pcmonitor_html_end - pcmonitor_html_start);
}

static esp_err_t status_handler(httpd_req_t *request)
{
    if (!take_lock()) {
        return send_json(request, "503 Service Unavailable", "{\"ok\":false,\"code\":\"busy\"}");
    }
    if (!authorized_locked(request)) {
        xSemaphoreGive(s_lock);
        return send_expired(request);
    }
    char body[192];
    const char *result = result_locked();
    snprintf(body, sizeof(body),
             "{\"ok\":true,\"language\":\"%s\",\"busy\":%s,\"result\":\"%s\"}",
             desktop_language_current() == DESKTOP_LANGUAGE_CHINESE ? "zh" : "en",
             strcmp(result, "testing") == 0 ? "true" : "false", result);
    xSemaphoreGive(s_lock);
    return send_json(request, "200 OK", body);
}

static bool read_config(httpd_req_t *request, pcmonitor_config_t *config)
{
    if (request->content_len == 0 || request->content_len >= BODY_CAPACITY) {
        return false;
    }
    char *body = malloc(request->content_len + 1);
    if (body == NULL) {
        return false;
    }
    size_t received = 0;
    while (received < request->content_len) {
        const int count = httpd_req_recv(request, body + received, request->content_len - received);
        if (count <= 0) {
            free(body);
            return false;
        }
        received += (size_t)count;
    }
    body[received] = '\0';
    cJSON *root = cJSON_ParseWithLengthOpts(body, received + 1, NULL, true);
    free(body);
    const cJSON *url = cJSON_GetObjectItemCaseSensitive(root, "base_url");
    const cJSON *user = cJSON_GetObjectItemCaseSensitive(root, "username");
    const cJSON *pass = cJSON_GetObjectItemCaseSensitive(root, "password");
    const bool valid = cJSON_IsString(url) && strlen(url->valuestring) < sizeof(config->base_url) &&
                       cJSON_IsString(user) && strlen(user->valuestring) < sizeof(config->username) &&
                       cJSON_IsString(pass) && strlen(pass->valuestring) < sizeof(config->password);
    if (valid) {
        strcpy(config->base_url, url->valuestring);
        strcpy(config->username, user->valuestring);
        strcpy(config->password, pass->valuestring);
    }
    cJSON_Delete(root);
    return valid;
}

static esp_err_t test_handler(httpd_req_t *request)
{
    if (!take_lock()) {
        return send_json(request, "503 Service Unavailable", "{\"ok\":false,\"code\":\"busy\"}");
    }
    bool authorized = authorized_locked(request);
    xSemaphoreGive(s_lock);
    if (!authorized) {
        return send_expired(request);
    }

    pcmonitor_config_t config = {0};
    if (!read_config(request, &config)) {
        return send_json(request, "400 Bad Request", "{\"ok\":false,\"code\":\"invalid\"}");
    }
    if (!take_lock()) {
        return send_json(request, "503 Service Unavailable", "{\"ok\":false,\"code\":\"busy\"}");
    }
    authorized = authorized_locked(request) && s_session.saved_until == 0;
    esp_err_t result = ESP_ERR_INVALID_STATE;
    if (authorized) {
        uint32_t job = 0;
        result = pcmonitor_service_submit(&config, &job);
        if (result == ESP_OK) {
            s_session.job = job;
        }
    }
    xSemaphoreGive(s_lock);
    if (!authorized) {
        return send_expired(request);
    }
    if (result == ESP_ERR_INVALID_ARG) {
        return send_json(request, "400 Bad Request", "{\"ok\":false,\"code\":\"invalid\"}");
    }
    if (result != ESP_OK) {
        return send_json(request, "409 Conflict", "{\"ok\":false,\"code\":\"busy\"}");
    }
    return send_json(request, "202 Accepted", "{\"ok\":true}");
}

static esp_err_t cancel_handler(httpd_req_t *request)
{
    if (!take_lock()) {
        return send_json(request, "503 Service Unavailable", "{\"ok\":false,\"code\":\"busy\"}");
    }
    if (!authorized_locked(request)) {
        xSemaphoreGive(s_lock);
        return send_expired(request);
    }
    end_locked();
    xSemaphoreGive(s_lock);
    return send_json(request, "200 OK", "{\"ok\":true}");
}

esp_err_t pcmonitor_web_register(httpd_handle_t server)
{
    const httpd_uri_t routes[PCMONITOR_WEB_ROUTE_COUNT] = {
        {.uri = "/pcmonitor", .method = HTTP_GET, .handler = page_handler},
        {.uri = "/api/pcmonitor", .method = HTTP_GET, .handler = status_handler},
        {.uri = "/api/pcmonitor", .method = HTTP_POST, .handler = test_handler},
        {.uri = "/api/pcmonitor", .method = HTTP_DELETE, .handler = cancel_handler},
    };
    for (size_t i = 0; i < PCMONITOR_WEB_ROUTE_COUNT; ++i) {
        const esp_err_t ret = httpd_register_uri_handler(server, &routes[i]);
        if (ret != ESP_OK) {
            return ret;
        }
    }
    return ESP_OK;
}
