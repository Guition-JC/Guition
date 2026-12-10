#include "desktop_app.h"
#include "desktop_font.h"
#include "desktop_language.h"
#include "monitor_collector.h"
#include "monitor_samples.h"
#include "monitor_theme.h"
#include "pcmonitor_service.h"
#include "pcmonitor_web.h"
#include "wifi_service.h"

#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

DESKTOP_APP_ICON_DECLARE(img_pcmonitor);

typedef enum {
    PAGE_SERVER,
    PAGE_PHONE,
    PAGE_DASHBOARD,
    PAGE_SETTINGS,
} page_t;

typedef enum {
    PHONE_IDLE,
    PHONE_START,
    PHONE_STOP,
} phone_action_t;

typedef struct {
    bool connected;
    bool start_failed;
    char url[PCMONITOR_WEB_URL_CAPACITY];
} phone_status_t;

static struct {
    SemaphoreHandle_t lock;
    TaskHandle_t task;
    phone_action_t action;
    phone_status_t status;
    bool stopping;
} s_phone;

static struct {
    desktop_app_host_t host;
    const lv_font_t *font;
    lv_obj_t *root, *setup, *body, *screen, *keyboard, *status, *link;
    lv_obj_t *api_url, *username, *password, *phone_content, *preview_tag;
    lv_timer_t *timer;
    MonitorUi *dashboard;
    pcmonitor_config_t draft;
    pcmonitor_config_t applied;
    phone_status_t phone;
    page_t page, previous;
    uint32_t last_job;
    uint32_t own_job;
    char rendered_qr[PCMONITOR_WEB_URL_CAPACITY];
    bool chinese, preview, has_config, closing;
    bool owns_collector, collector_pending;
} s_app;

#define TR(zh, en) (s_app.chinese ? (zh) : (en))

static bool show(page_t page);

static void phone_task(void *argument)
{
    (void)argument;
    phone_status_t status = {0};
    char session_ip[16] = {0};
    for (;;) {
        xSemaphoreTake(s_phone.lock, portMAX_DELAY);
        const bool stopping = s_phone.stopping;
        const phone_action_t action = s_phone.action;
        s_phone.action = PHONE_IDLE;
        xSemaphoreGive(s_phone.lock);
        if (stopping) {
            break;
        }

        wifi_service_connection_info_t wifi = {0};
        status.connected = wifi_service_get_connection_info(&wifi) && *wifi.ipv4;
        if (action == PHONE_STOP || (status.url[0] &&
                (!status.connected || strcmp(session_ip, wifi.ipv4) || !pcmonitor_web_active()))) {
            pcmonitor_web_end();
            status.url[0] = '\0';
            status.start_failed = false;
        }
        if (action == PHONE_START) {
            status.start_failed = !status.connected ||
                pcmonitor_web_begin(wifi.ipv4, status.url, sizeof(status.url)) != ESP_OK;
            if (status.start_failed) {
                status.url[0] = '\0';
            } else {
                snprintf(session_ip, sizeof(session_ip), "%s", wifi.ipv4);
            }
        }

        xSemaphoreTake(s_phone.lock, portMAX_DELAY);
        s_phone.status = status;
        xSemaphoreGive(s_phone.lock);
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(250));
    }

    pcmonitor_web_end();
    xSemaphoreTake(s_phone.lock, portMAX_DELAY);
    s_phone.task = NULL;
    xSemaphoreGive(s_phone.lock);
    vTaskDelete(NULL);
}

static bool request_phone(phone_action_t action)
{
    if (xSemaphoreTake(s_phone.lock, 0) != pdTRUE) {
        return false;
    }
    const bool ready = s_phone.task && !s_phone.stopping;
    if (ready) {
        s_phone.action = action;
        s_phone.status.start_failed = false;
        xTaskNotifyGive(s_phone.task);
    }
    xSemaphoreGive(s_phone.lock);
    return ready;
}

static void set_status(const char *message)
{
    if (s_app.status) {
        lv_label_set_text(s_app.status, message);
    }
}

static void hide_keyboard(void)
{
    if (s_app.keyboard) {
        lv_obj_set_hidden(s_app.keyboard, true);
        lv_keyboard_set_textarea(s_app.keyboard, NULL);
        lv_obj_set_height(s_app.body, s_app.host.height - 56);
    }
}

static void keyboard_done(lv_event_t *event)
{
    (void)event;
    hide_keyboard();
}

static void focus_field(lv_event_t *event)
{
    lv_obj_t *field = lv_event_get_target_obj(event);
    if (!s_app.keyboard) {
        s_app.keyboard = lv_keyboard_create(s_app.setup);
        lv_obj_set_size(s_app.keyboard, s_app.host.width, 189);
        lv_obj_align(s_app.keyboard, LV_ALIGN_BOTTOM_MID, 0, 0);
        lv_obj_add_event_cb(s_app.keyboard, keyboard_done, LV_EVENT_READY, NULL);
        lv_obj_add_event_cb(s_app.keyboard, keyboard_done, LV_EVENT_CANCEL, NULL);
    }
    lv_keyboard_set_textarea(s_app.keyboard, field);
    lv_obj_set_hidden(s_app.keyboard, false);
    lv_obj_set_height(s_app.body, s_app.host.height - 245);
    lv_obj_update_layout(s_app.body);
    lv_obj_scroll_to_view_recursive(field, LV_ANIM_OFF);
}

static lv_obj_t *panel(lv_obj_t *parent, int x, int y, int w, int h, bool framed)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_bg_color(obj, lv_color_hex(framed ? MONITOR_PANEL : MONITOR_SCREEN), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(obj, framed ? 1 : 0, 0);
    lv_obj_set_style_border_color(obj, lv_color_hex(MONITOR_BORDER), 0);
    lv_obj_set_style_radius(obj, framed ? 4 : 0, 0);
    lv_obj_set_style_pad_all(obj, framed ? 12 : 0, 0);
    lv_obj_set_scrollable(obj, false);
    return obj;
}

static lv_obj_t *label(lv_obj_t *parent, const char *text, int x, int y, int width)
{
    lv_obj_t *obj = lv_label_create(parent);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_width(obj, width);
    lv_obj_set_style_text_color(obj, lv_color_hex(MONITOR_TEXT), 0);
    lv_obj_set_style_text_font(obj, s_app.font, 0);
    lv_label_set_text(obj, text);
    return obj;
}

static void button(lv_obj_t *parent, const char *text, int x, int y, int width,
                   lv_event_cb_t cb)
{
    lv_obj_t *obj = lv_button_create(parent);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, width, 44);
    lv_obj_set_style_bg_color(obj, lv_color_hex(MONITOR_PANEL), 0);
    lv_obj_set_style_border_color(obj, lv_color_hex(MONITOR_BORDER), 0);
    lv_obj_set_style_border_width(obj, 1, 0);
    lv_obj_set_style_radius(obj, 4, 0);
    lv_obj_t *caption = label(obj, text, 0, 0, lv_pct(100));
    lv_obj_set_style_text_align(caption, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(caption);
    lv_obj_add_event_cb(obj, cb, LV_EVENT_CLICKED, NULL);
}

static lv_obj_t *field(lv_obj_t *parent, const char *title, const char *value,
                       int y, int width, size_t max, bool password)
{
    label(parent, title, 0, y, width);
    lv_obj_t *obj = lv_textarea_create(parent);
    lv_obj_set_pos(obj, 0, y + 28);
    lv_obj_set_size(obj, width, 42);
    lv_textarea_set_one_line(obj, true);
    lv_textarea_set_max_length(obj, max);
    lv_textarea_set_password_mode(obj, password);
    lv_textarea_set_text(obj, value);
    lv_obj_set_style_text_font(obj, s_app.font, 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(MONITOR_SCREEN), 0);
    lv_obj_set_style_text_color(obj, lv_color_hex(MONITOR_TEXT), 0);
    lv_obj_set_style_border_color(obj, lv_color_hex(MONITOR_BORDER), 0);
    lv_obj_add_event_cb(obj, focus_field, LV_EVENT_FOCUSED, NULL);
    lv_obj_add_event_cb(obj, focus_field, LV_EVENT_CLICKED, NULL);
    return obj;
}

static bool copy_field(char *buffer, size_t size, lv_obj_t *field)
{
    const char *value = lv_textarea_get_text(field);
    int copied = snprintf(buffer, size, "%s", value);
    return copied >= 0 && (size_t)copied < size;
}

static void request_close(lv_event_t *event)
{
    (void)event;
    if (s_app.host.request_close) {
        s_app.host.request_close();
    }
}

static void go_server(lv_event_t *event)
{
    (void)event;
    show(PAGE_SERVER);
}

static void go_settings(lv_event_t *event)
{
    (void)event;
    show(PAGE_SETTINGS);
}

static void go_phone(lv_event_t *event)
{
    (void)event;
    s_app.previous = s_app.page;
    show(PAGE_PHONE);
    if (!request_phone(PHONE_START)) {
        set_status(TR("网络正在处理其他操作，请返回后重试。", "Network busy. Go back and retry."));
    } else {
        set_status(TR("正在开启手机配置…", "Opening phone setup…"));
    }
}

static void close_phone(lv_event_t *event)
{
    (void)event;
    if (request_phone(PHONE_STOP)) {
        show(s_app.previous);
    } else {
        set_status(TR("配置正在结束，请稍候。", "Closing setup. Please wait."));
    }
}

static void go_dashboard(lv_event_t *event)
{
    (void)event;
    s_app.preview = !s_app.has_config;
    show(PAGE_DASHBOARD);
}

static void preview_dashboard(lv_event_t *event)
{
    (void)event;
    s_app.preview = true;
    show(PAGE_DASHBOARD);
}

static void save_server(lv_event_t *event)
{
    (void)event;
    hide_keyboard();
    if (!copy_field(s_app.draft.base_url, sizeof(s_app.draft.base_url), s_app.api_url) ||
        !copy_field(s_app.draft.username, sizeof(s_app.draft.username), s_app.username) ||
        !copy_field(s_app.draft.password, sizeof(s_app.draft.password), s_app.password)) {
        set_status(TR("输入内容过长。", "Input is too long."));
        return;
    }
    esp_err_t result = pcmonitor_service_submit(&s_app.draft, &s_app.own_job);
    set_status(result == ESP_OK ? TR("正在测试 Glances 连接…", "Testing Glances connection…")
               : result == ESP_ERR_INVALID_ARG ? TR("请输入有效的 API 地址和认证信息。",
                                                    "Enter a valid API URL and credentials.")
               : TR("请检查 Wi-Fi 连接或等待当前测试完成。", "Check Wi-Fi or wait for the current test."));
}

static void build_server(int left, int right)
{
    lv_obj_t *form = panel(s_app.body, 0, 50, left, 360, true);
    const int width = left - 26;
    s_app.api_url = field(form, TR("Glances API 地址", "Glances API URL"),
                          s_app.draft.base_url, 0, width, 255, false);
    lv_textarea_set_placeholder_text(s_app.api_url, "http://192.168.1.100:61208/api/4");
    s_app.username = field(form, TR("用户名（可选）", "Username (optional)"),
                           s_app.draft.username, 76, width, 63, false);
    s_app.password = field(form, TR("密码（可选）", "Password (optional)"),
                           s_app.draft.password, 152, width, 127, true);
    button(form, TR("测试并保存", "Test and save"), width - 158, 229, 158, save_server);
    s_app.status = label(form, "", 0, 280, width);

    lv_obj_t *aside = panel(s_app.body, left + 16, 50, right, 250, true);
    label(aside, TR("连接电脑", "Connect to your PC"), 0, 0, right - 26);
    label(aside, TR("在电脑上运行 glances -w。填写电脑的局域网 IP。未启用认证时，账号和密码留空。",
                    "Run glances -w on your PC. Enter its LAN IP. Leave credentials blank if authentication is disabled."),
          0, 35, right - 26);
    button(aside, TR("扫码配置", "Scan to configure"), 0, 166, right - 26, go_phone);
}

static void draw_qr(lv_obj_t *card, const char *payload, int size)
{
    lv_obj_t *qr = lv_qrcode_create(card);
    lv_qrcode_set_size(qr, size);
    lv_qrcode_set_dark_color(qr, lv_color_black());
    lv_qrcode_set_light_color(qr, lv_color_white());
    lv_obj_set_style_border_color(qr, lv_color_white(), 0);
    lv_obj_set_style_border_width(qr, 10, 0);
    lv_obj_set_pos(qr, 12, 38);
    if (lv_qrcode_update(qr, payload, strlen(payload)) != LV_RESULT_OK) {
        lv_obj_set_hidden(qr, true);
        set_status(TR("二维码不可用，请使用屏幕上的手动连接信息。", "QR unavailable. Use the connection details shown."));
    }
}

static void update_phone(void)
{
    if (!s_app.phone_content) {
        return;
    }
    if (s_app.phone.start_failed) {
        set_status(s_app.phone.connected
            ? TR("无法开启手机配置，请返回后重试。", "Phone setup unavailable. Go back and retry.")
            : TR("请返回桌面，使用系统 Wi-Fi 应用联网。", "Return to the desktop and connect using the Wi-Fi app."));
    }
    if (!strcmp(s_app.rendered_qr, s_app.phone.url)) {
        return;
    }
    snprintf(s_app.rendered_qr, sizeof(s_app.rendered_qr), "%s", s_app.phone.url);
    lv_obj_clean(s_app.phone_content);
    if (!*s_app.phone.url) {
        set_status(TR("配置会话已结束。", "The setup session has ended."));
        return;
    }

    const int width = lv_obj_get_width(s_app.phone_content);
    lv_obj_t *card = panel(s_app.phone_content, 0, 0, width, 288, true);
    label(card, TR("打开配置网页", "Open configuration page"), 0, 0, width - 26);
    draw_qr(card, s_app.phone.url, 126);
    lv_obj_t *url = label(card, s_app.phone.url, 0, 193, width - 26);
    lv_label_set_long_mode(url, LV_LABEL_LONG_MODE_WRAP);
    set_status(TR("手机与设备需在同一网络。", "Connect your phone to the same network."));
}

static bool build_dashboard(const MonitorSnapshot *snapshot)
{
    const int width = s_app.host.width;
    const int height = s_app.host.height;
    s_app.screen = panel(s_app.root, 0, 0, width, height, false);
    s_app.dashboard = monitor_ui_create_with_snapshot(s_app.screen, snapshot);
    if (!s_app.dashboard) {
        lv_obj_delete(s_app.screen);
        s_app.screen = NULL;
        return false;
    }

    button(s_app.screen, TR("设置", "Settings"), width - 164, 2, 76, go_settings);
    button(s_app.screen, TR("桌面", "Home"), width - 82, 2, 72, request_close);
    s_app.preview_tag = label(s_app.screen, TR("样例预览 · 非实时数据", "Preview · Sample data"),
                              12, 3, 275);
    lv_obj_set_style_bg_color(s_app.preview_tag, lv_color_hex(MONITOR_SCREEN), 0);
    lv_obj_set_style_bg_opa(s_app.preview_tag, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(s_app.preview_tag, lv_color_hex(MONITOR_AMBER), 0);
    return true;
}

static void build_setup(void)
{
    const int width = s_app.host.width;
    const int height = s_app.host.height;
    s_app.setup = panel(s_app.root, 0, 0, width, height, false);
    label(s_app.setup, "PCMonitor", 24, 15, 150);
    s_app.link = label(s_app.setup, "", width - 390, 15, 290);
    button(s_app.setup, TR("桌面", "Home"), width - 82, 2, 72, request_close);
    s_app.body = panel(s_app.setup, 24, 56, width - 48, height - 56, false);
    lv_obj_set_scrollable(s_app.body, true);
    lv_obj_set_scroll_dir(s_app.body, LV_DIR_VER);
}

static bool show(page_t page)
{
    hide_keyboard();
    if (page == PAGE_DASHBOARD) {
        MonitorSnapshot sample;
        const MonitorSnapshot *snapshot = NULL;
        if (s_app.preview) {
            if (monitor_samples_load(NULL, &sample)) snapshot = &sample;
        } else if (s_app.owns_collector) {
            snapshot = monitor_collector_snapshot(true);
        }

        if (!s_app.dashboard) {
            if (!build_dashboard(snapshot)) {
                set_status(TR("无法打开监控面板。", "Unable to open dashboard."));
                return false;
            }
        } else if (snapshot) {
            monitor_ui_set_snapshot(s_app.dashboard, snapshot);
        }
        if (s_app.setup) lv_obj_set_hidden(s_app.setup, true);
        lv_obj_set_hidden(s_app.screen, false);
        lv_obj_set_hidden(s_app.preview_tag, !s_app.preview);
        s_app.page = page;
        s_app.status = s_app.phone_content = NULL;
        return true;
    }

    s_app.page = page;
    s_app.status = s_app.phone_content = NULL;
    s_app.rendered_qr[0] = '\0';
    if (s_app.screen) lv_obj_set_hidden(s_app.screen, true);
    if (!s_app.setup) build_setup();
    lv_obj_set_hidden(s_app.setup, false);
    lv_obj_clean(s_app.body);
    lv_obj_scroll_to_y(s_app.body, 0, LV_ANIM_OFF);
    const int width = s_app.host.width - 48;
    const int left = (width - 16) * 57 / 100;
    const int right = width - left - 16;
    const char *title = page == PAGE_SERVER ? TR("连接监控服务", "Connect Glances")
                        : page == PAGE_PHONE ? TR("扫码配置", "Scan to configure")
                        : TR("连接设置", "Connection settings");
    label(s_app.body, title, 0, 8, width - 164);

    switch (page) {
    case PAGE_SERVER:
        build_server(left, right);
        button(s_app.body, TR("查看样例", "Sample preview"), width - 156, 0, 156, preview_dashboard);
        break;
    case PAGE_PHONE:
        s_app.phone_content = panel(s_app.body, 0, 50, width, 299, false);
        lv_obj_update_layout(s_app.phone_content);
        s_app.status = label(s_app.body, "", 0, 360, width);
        button(s_app.body, TR("取消", "Cancel"), width - 130, 0, 130, close_phone);
        update_phone();
        break;
    case PAGE_SETTINGS:
        button(s_app.body, TR("监控服务", "Glances server"), 0, 58, left, go_server);
        button(s_app.body, TR("扫码配置", "Scan to configure"), 0, 116, left, go_phone);
        button(s_app.body, TR("返回监控", "Back to monitor"), 0, 174, left, go_dashboard);
        break;
    case PAGE_DASHBOARD:
        break;
    }
    return true;
}

static void refresh_phone(void)
{
    if (xSemaphoreTake(s_phone.lock, 0) != pdTRUE) {
        return;
    }
    s_app.phone = s_phone.status;
    xSemaphoreGive(s_phone.lock);
    const char *link = s_app.phone.connected
        ? TR("Wi-Fi 已连接", "Wi-Fi connected")
        : TR("未联网 · 请使用系统 Wi-Fi", "Offline · Use the Wi-Fi app");
    if (s_app.link && strcmp(lv_label_get_text(s_app.link), link)) {
        lv_label_set_text(s_app.link, link);
    }
    update_phone();
}

static bool apply_saved_config(void)
{
    pcmonitor_config_t next = {0};
    bool applied = pcmonitor_service_get_config(&next);
    if (applied && (!s_app.has_config || memcmp(&next, &s_app.applied, sizeof(next)))) {
        applied = !s_app.owns_collector ||
                  monitor_collector_configure(next.base_url, next.username, next.password) == ESP_OK;
        if (applied) {
            s_app.has_config = true;
            s_app.applied = next;
            s_app.draft = next;
        }
    }
    memset(&next, 0, sizeof(next));
    return applied;
}

static void update_config(void)
{
    uint32_t id;
    bool busy;
    esp_err_t result;
    pcmonitor_service_status(&id, &busy, &result);
    if (!id || id == s_app.last_job || busy) {
        return;
    }
    if (result == ESP_OK) {
        if (!apply_saved_config()) {
            return;
        }
        s_app.draft = s_app.applied;
        s_app.preview = false;
        show(PAGE_DASHBOARD);
    } else if (id == s_app.own_job && s_app.page == PAGE_SERVER) {
        set_status(result == ESP_ERR_INVALID_STATE
                       ? TR("连接未完成。请确认网络和系统时间。", "Check Wi-Fi and system time, then retry.")
                       : result == ESP_ERR_INVALID_RESPONSE
                             ? TR("认证失败，请检查用户名和密码。", "Authentication failed. Check the username and password.")
                             : TR("测试失败，请检查 API 地址和网络。", "Test failed. Check the API URL and network."));
    }
    s_app.last_job = id;
}

static esp_err_t start_collector(void)
{
    const esp_err_t result = monitor_collector_start();
    s_app.owns_collector = result == ESP_OK;
    s_app.collector_pending = result == ESP_ERR_INVALID_STATE;
    return result;
}

static void refresh(lv_timer_t *timer)
{
    (void)timer;
    refresh_phone();
    if (s_app.collector_pending && start_collector() == ESP_OK) {
        s_app.has_config = false;
        apply_saved_config();
    }
    update_config();
    if (!s_app.owns_collector) {
        return;
    }
    monitor_collector_pause(s_app.preview || !s_app.phone.connected || !s_app.has_config);
    if (s_app.page == PAGE_DASHBOARD && !s_app.preview) {
        monitor_collector_present(s_app.dashboard);
    }
}

static bool prepare_close(void)
{
    if (!s_app.closing) {
        s_app.closing = true;
        if (s_app.timer) {
            lv_timer_pause(s_app.timer);
        }
    }

    bool phone_closed = true;
    if (s_phone.lock) {
        if (xSemaphoreTake(s_phone.lock, 0) != pdTRUE) {
            return false;
        }
        s_phone.stopping = true;
        phone_closed = s_phone.task == NULL;
        if (s_phone.task) {
            xTaskNotifyGive(s_phone.task);
        }
        xSemaphoreGive(s_phone.lock);
    }
    const bool collector_closed = !s_app.owns_collector || monitor_collector_prepare_close();
    const bool service_closed = pcmonitor_service_prepare_close();
    return phone_closed && collector_closed && service_closed;
}

static void close_app(void)
{
    if (s_app.timer) {
        lv_timer_delete(s_app.timer);
    }
    if (s_app.root) {
        lv_obj_delete(s_app.root);
    }
    if (s_app.owns_collector) {
        monitor_collector_release();
    }
    if (s_phone.lock) {
        vSemaphoreDelete(s_phone.lock);
    }
    memset(&s_phone, 0, sizeof(s_phone));
    memset(&s_app, 0, sizeof(s_app));
}

static bool open_app(const desktop_app_host_t *host)
{
    if (pcmonitor_service_start() != ESP_OK) {
        return false;
    }
    const esp_err_t collector_result = start_collector();
    if (collector_result != ESP_OK && collector_result != ESP_ERR_INVALID_STATE) {
        pcmonitor_service_prepare_close();
        return false;
    }
    s_phone.lock = xSemaphoreCreateMutex();
    if (!s_phone.lock) {
        return false;
    }

    s_app.host = *host;
    s_app.font = desktop_font_get_primary();
    if (!s_app.font) {
        s_app.font = lv_font_get_default();
    }
    s_app.chinese = desktop_language_current() == DESKTOP_LANGUAGE_CHINESE;
    monitor_ui_set_style(s_app.chinese, s_app.font);
    const int width = host->width;
    const int height = host->height;
    s_app.root = panel(host->body, 0, 0, width, height, false);
    s_app.timer = lv_timer_create(refresh, 250, NULL);
    if (!s_app.timer) {
        return false;
    }
    if (xTaskCreate(phone_task, "pcmonitor-phone", 4096, NULL, 4, &s_phone.task) != pdPASS) {
        return false;
    }

    apply_saved_config();
    return show(s_app.has_config ? PAGE_DASHBOARD : PAGE_SERVER);
}

DESKTOP_APP_REGISTER(pcmonitor) = {
    .key = "pcmonitor",
    .title = "PCMonitor",
    .order = 15,
    .color_hex = MONITOR_BORDER,
    .canvas_hex = MONITOR_SCREEN,
    .icon = DESKTOP_APP_ICON(img_pcmonitor),
    .full_bleed = true,
    .open = open_app,
    .prepare_close = prepare_close,
    .close = close_app,
};
