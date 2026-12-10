#include "app_wifi_connection_view.h"

#include <stdio.h>
#include <string.h>

#include "app_wifi_widgets.h"
#include "desktop_language.h"
#include "wifi_service.h"

#define L(key) desktop_language_lookup(key)

static lv_obj_t *s_ssid_label;
static lv_obj_t *s_ip_label;
static lv_obj_t *s_signal_label;
static lv_obj_t *s_disconnect_button;
static wifi_service_connection_info_t s_shown;
static bool s_shown_valid;

static lv_obj_t *make_connection_field(lv_obj_t *parent, const char *title, const char *value)
{
    lv_obj_t *field = lv_obj_create(parent);
    app_wifi_style_panel(field, APP_WIFI_C_SURFACE, 0);
    lv_obj_set_width(field, LV_PCT(26));
    lv_obj_set_height(field, LV_PCT(100));
    lv_obj_set_flex_flow(field, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(field, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *title_label = app_wifi_make_flex_label(field, title, APP_WIFI_C_INK_MUTED);
    lv_obj_set_style_text_align(title_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t *value_label = app_wifi_make_flex_label(field, value, APP_WIFI_C_INK);
    lv_obj_set_style_text_align(value_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(value_label, LV_LABEL_LONG_DOT);
    return value_label;
}

/**
 * @brief Disconnect the active station connection.
 * @param event LVGL button event.
 */
static void disconnect_button_cb(lv_event_t *event)
{
    (void)event;
    const esp_err_t ret = wifi_service_disconnect();
    app_wifi_connection_view_update(wifi_service_get_state());
    if (ret != ESP_OK) {
        s_shown_valid = false;
        lv_label_set_text(s_signal_label, L(DESKTOP_TEXT_WIFI_ERROR_DISCONNECT_FAILED));
    }
}

void app_wifi_connection_view_reset(void)
{
    s_ssid_label = NULL;
    s_ip_label = NULL;
    s_signal_label = NULL;
    s_disconnect_button = NULL;
    s_shown_valid = false;
}

void app_wifi_connection_view_create(lv_obj_t *parent)
{
    app_wifi_connection_view_reset();

    lv_obj_t *card = lv_obj_create(parent);
    app_wifi_style_panel(card, APP_WIFI_C_SURFACE, 14);
    lv_obj_set_width(card, LV_PCT(100));
    lv_obj_set_height(card, LV_PCT(15));
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    s_ssid_label = make_connection_field(card, L(DESKTOP_TEXT_WIFI_FIELD_CURRENT),
                                         L(DESKTOP_TEXT_WIFI_FIELD_DISCONNECTED));
    s_ip_label = make_connection_field(card, "IPv4", "--");
    s_signal_label = make_connection_field(card, L(DESKTOP_TEXT_WIFI_FIELD_SIGNAL), "--");
    s_disconnect_button = app_wifi_make_button(card, L(DESKTOP_TEXT_WIFI_ACTION_DISCONNECT),
                                                0, 0, 1, 1,
                                                APP_WIFI_C_MUTED, disconnect_button_cb, NULL);
    lv_obj_set_width(s_disconnect_button, LV_PCT(20));
    lv_obj_set_height(s_disconnect_button, LV_PCT(80));
    app_wifi_connection_view_update(wifi_service_get_state());
}

/**
 * @brief Read the service status and update network detail fields.
 */
void app_wifi_connection_view_update(wifi_service_state_t state)
{
    if (s_ssid_label == NULL || s_ip_label == NULL || s_signal_label == NULL) {
        return;
    }

    wifi_service_connection_info_t info = {0};
    const bool connected = wifi_service_get_connection_info(&info);
    lv_obj_set_state(s_disconnect_button, LV_STATE_DISABLED,
                     !connected || state == WIFI_SERVICE_STATE_CONNECTING);

    /* A long SSID can be ellipsized in the label. Compare the full service values. */
    const bool link_changed = !s_shown_valid || connected != s_shown.connected;
    if (link_changed || (connected && strcmp(info.ssid, s_shown.ssid) != 0)) {
        lv_label_set_text(s_ssid_label, connected ? info.ssid : L(DESKTOP_TEXT_WIFI_FIELD_DISCONNECTED));
    }
    if (link_changed || (connected && strcmp(info.ipv4, s_shown.ipv4) != 0)) {
        lv_label_set_text(s_ip_label, connected ? info.ipv4 : "--");
    }
    if (link_changed || (connected && (info.rssi != s_shown.rssi || info.channel != s_shown.channel))) {
        char signal_text[48] = "--";
        if (connected) {
            snprintf(signal_text, sizeof(signal_text), L(DESKTOP_TEXT_WIFI_FIELD_SIGNAL_VALUE),
                     info.rssi, (unsigned int)info.channel);
        }
        lv_label_set_text(s_signal_label, signal_text);
    }
    s_shown = info;
    s_shown.connected = connected;
    s_shown_valid = true;
}
