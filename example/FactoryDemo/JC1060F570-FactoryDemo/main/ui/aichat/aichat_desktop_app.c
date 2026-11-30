#include "desktop_app.h"
#include "desktop_app_close_work.h"

#include <stdio.h>
#include <inttypes.h>
#include <string.h>
#include "aichat_app.h"
#include "aichat_audio_gmf.h"
#include "aichat_audio_playback.h"
#include "aichat_view.h"
#include "aichat_xiaozhi.h"
#include "esp_gmf_afe.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "desktop_theme.h"
#include "music_player_service.h"

#define L(key) desktop_language_lookup(key)

static const desktop_app_host_t *s_host;
static aichat_app_t *s_aichat_app;
static aichat_view_t *s_aichat_view;
static aichat_audio_gmf_t *s_aichat_audio;
static aichat_audio_playback_t *s_aichat_playback;
static aichat_xiaozhi_t *s_aichat_xiaozhi;
static QueueHandle_t s_aichat_event_queue;
static lv_timer_t *s_aichat_poll_timer;
static atomic_bool s_aichat_accept_events;
static desktop_app_close_work_t s_aichat_close_work;
static bool s_aichat_app_open;

typedef enum {
    AICHAT_UI_EVENT_CONNECTED = 0,
    AICHAT_UI_EVENT_DISCONNECTED,
    AICHAT_UI_EVENT_AUDIO_OPENED,
    AICHAT_UI_EVENT_AUDIO_CLOSED,
    AICHAT_UI_EVENT_TEXT,
    AICHAT_UI_EVENT_TTS_START,
    AICHAT_UI_EVENT_TTS_STOP,
    AICHAT_UI_EVENT_ERROR,
    AICHAT_UI_EVENT_WAKEUP,
    AICHAT_UI_EVENT_VAD_END,
    AICHAT_UI_EVENT_WAKEUP_END,
    AICHAT_UI_EVENT_SERVER_GOODBYE,
} aichat_ui_event_kind_t;

typedef struct {
    aichat_ui_event_kind_t kind;
    esp_xiaozhi_chat_text_role_t role;
    esp_err_t error;
    char text[192];
} aichat_ui_event_t;

static void aichat_ui_intent_cb(aichat_view_intent_t intent, void *user_data);
static void aichat_ui_cleanup(void);
static void aichat_ui_render(void);
static void aichat_ui_set_binding_notice(const aichat_xiaozhi_status_t *status,
                                         bool transport_failure);
static void aichat_ui_set_uplink_enabled(bool enabled)
{
    if (s_aichat_audio != NULL) {
        aichat_audio_gmf_set_uplink_enabled(s_aichat_audio, enabled);
        if (aichat_audio_gmf_is_running(s_aichat_audio) &&
            aichat_audio_gmf_set_listening_profile(s_aichat_audio, enabled) != ESP_OK) {
            ESP_LOGW("AIChatUI", "Failed to apply AFE profile listening=%d", enabled);
        }
    }
    if (s_aichat_xiaozhi != NULL) {
        aichat_xiaozhi_set_uplink_enabled(s_aichat_xiaozhi, enabled);
    }
}

static void aichat_ui_post_event(const aichat_ui_event_t *event)
{
    if (event == NULL || !s_aichat_accept_events || s_aichat_event_queue == NULL) {
        return;
    }
    if (xQueueSend(s_aichat_event_queue, event, 0) != pdTRUE) {
        ESP_LOGW("AIChatUI", "event queue full, dropping event=%d", event->kind);
    }
}

static void aichat_audio_pcm_cb(const uint8_t *data, size_t len, void *context)
{
    static uint32_t queued_frames;
    static uint32_t ignored_frames;
    (void)context;
    if (data == NULL || len == 0U || !s_aichat_accept_events ||
        s_aichat_xiaozhi == NULL || s_aichat_app == NULL) {
        return;
    }
    if (aichat_app_state(s_aichat_app) != AICHAT_STATE_LISTENING) {
        ignored_frames++;
        if ((ignored_frames % 25U) == 0U) {
            ESP_LOGI("AIChatUI", "AFE Opus ignored while state=%s, frames=%" PRIu32,
                     aichat_state_name(aichat_app_state(s_aichat_app)), ignored_frames);
        }
        return;
    }
    const esp_err_t ret = aichat_xiaozhi_enqueue_audio(s_aichat_xiaozhi, data, len);
    if (ret == ESP_OK) {
        queued_frames++;
        if ((queued_frames % 25U) == 0U) {
            ESP_LOGI("AIChatUI", "AFE Opus queued to Xiaozhi, frames=%" PRIu32
                     ", last_bytes=%u", queued_frames, (unsigned)len);
        }
    } else if (ret != ESP_ERR_TIMEOUT) {
        ESP_LOGW("AIChatUI", "failed to queue Opus audio: %s", esp_err_to_name(ret));
    }
}

static void aichat_audio_afe_cb(int event_type, void *event_data, void *context)
{
    (void)event_data;
    (void)context;
    ESP_LOGI("AIChatUI", "AFE event=%d", event_type);
    if (event_type == ESP_GMF_AFE_EVT_WAKEUP_START) {
        const aichat_ui_event_t event = {.kind = AICHAT_UI_EVENT_WAKEUP};
        aichat_ui_post_event(&event);
    } else if (event_type == ESP_GMF_AFE_EVT_VAD_END) {
        const aichat_ui_event_t event = {.kind = AICHAT_UI_EVENT_VAD_END};
        aichat_ui_post_event(&event);
    } else if (event_type == ESP_GMF_AFE_EVT_WAKEUP_END) {
        const aichat_ui_event_t event = {.kind = AICHAT_UI_EVENT_WAKEUP_END};
        aichat_ui_post_event(&event);
    }
}

static void aichat_xiaozhi_event_cb(aichat_xiaozhi_event_t event, const void *data,
                                    void *context)
{
    (void)context;
    aichat_ui_event_t ui_event = {0};
    switch (event) {
    case AICHAT_XIAOZHI_EVENT_CONNECTED:
        ui_event.kind = AICHAT_UI_EVENT_CONNECTED;
        break;
    case AICHAT_XIAOZHI_EVENT_DISCONNECTED:
        ui_event.kind = AICHAT_UI_EVENT_DISCONNECTED;
        break;
    case AICHAT_XIAOZHI_EVENT_AUDIO_CHANNEL_OPENED:
        ui_event.kind = AICHAT_UI_EVENT_AUDIO_OPENED;
        break;
    case AICHAT_XIAOZHI_EVENT_AUDIO_CHANNEL_CLOSED:
        ui_event.kind = AICHAT_UI_EVENT_AUDIO_CLOSED;
        break;
    case AICHAT_XIAOZHI_EVENT_SERVER_GOODBYE:
        ui_event.kind = AICHAT_UI_EVENT_SERVER_GOODBYE;
        break;
    case AICHAT_XIAOZHI_EVENT_CHAT_TEXT: {
        const esp_xiaozhi_chat_text_data_t *text = data;
        if (text == NULL || text->text == NULL) {
            return;
        }
        ui_event.kind = AICHAT_UI_EVENT_TEXT;
        ui_event.role = text->role;
        (void)snprintf(ui_event.text, sizeof(ui_event.text), "%s", text->text);
        break;
    }
    case AICHAT_XIAOZHI_EVENT_CHAT_TTS_STATE: {
        const esp_xiaozhi_chat_tts_state_t *tts = data;
        if (tts == NULL) {
            return;
        }
        if (tts->state == ESP_XIAOZHI_CHAT_TTS_STATE_START) {
            ui_event.kind = AICHAT_UI_EVENT_TTS_START;
        } else if (tts->state == ESP_XIAOZHI_CHAT_TTS_STATE_STOP) {
            ui_event.kind = AICHAT_UI_EVENT_TTS_STOP;
        } else {
            return;
        }
        break;
    }
    case AICHAT_XIAOZHI_EVENT_CHAT_ERROR: {
        const esp_xiaozhi_chat_error_info_t *error = data;
        ui_event.kind = AICHAT_UI_EVENT_ERROR;
        ui_event.error = error == NULL ? ESP_FAIL : error->code;
        break;
    }
    default:
        return;
    }
    aichat_ui_post_event(&ui_event);
}

static void aichat_ui_poll_cb(lv_timer_t *timer)
{
    (void)timer;
    if (s_aichat_app == NULL || s_aichat_xiaozhi == NULL || s_aichat_event_queue == NULL) {
        return;
    }
    aichat_ui_event_t event = {0};
    for (unsigned int i = 0U; i < 8U &&
                            xQueueReceive(s_aichat_event_queue, &event, 0) == pdTRUE; ++i) {
        aichat_state_t state = aichat_app_state(s_aichat_app);
        switch (event.kind) {
        case AICHAT_UI_EVENT_CONNECTED:
            ESP_LOGI("AIChatUI", "Xiaozhi transport connected");
            aichat_ui_set_binding_notice(NULL, false);
            if (!aichat_xiaozhi_is_session_ready(s_aichat_xiaozhi)) {
                const esp_err_t ret = aichat_xiaozhi_open_audio(s_aichat_xiaozhi);
                if (ret != ESP_OK) {
                    ESP_LOGE("AIChatUI", "Xiaozhi audio channel open failed: %s",
                             esp_err_to_name(ret));
                    (void)aichat_app_dispatch(s_aichat_app, AICHAT_EVENT_TRANSPORT_ERROR);
                }
            }
            break;
        case AICHAT_UI_EVENT_AUDIO_OPENED:
            if (state == AICHAT_STATE_CONNECTING) {
                (void)aichat_app_dispatch(s_aichat_app, AICHAT_EVENT_AUDIO_CHANNEL_OPENED);
            }
            break;
        case AICHAT_UI_EVENT_SERVER_GOODBYE:
            ESP_LOGI("AIChatUI", "Xiaozhi server closed the conversation");
            aichat_ui_set_uplink_enabled(false);
            if (s_aichat_playback != NULL) {
                (void)aichat_audio_playback_stop(s_aichat_playback);
            }
            if (s_aichat_audio != NULL) {
                const esp_err_t ret = aichat_audio_gmf_end_wake_session(s_aichat_audio);
                if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
                    ESP_LOGW("AIChatUI", "Failed to end local wake session: %s",
                             esp_err_to_name(ret));
                }
            }
            if (state != AICHAT_STATE_IDLE && state != AICHAT_STATE_STOPPING &&
                state != AICHAT_STATE_CLOSED) {
                (void)aichat_app_dispatch(s_aichat_app, AICHAT_EVENT_SERVER_GOODBYE);
            }
            break;
        case AICHAT_UI_EVENT_AUDIO_CLOSED:
        case AICHAT_UI_EVENT_DISCONNECTED:
        case AICHAT_UI_EVENT_ERROR:
            aichat_ui_set_uplink_enabled(false);
            aichat_ui_set_binding_notice(NULL, true);
            if (state != AICHAT_STATE_STOPPING && state != AICHAT_STATE_CLOSED &&
                state != AICHAT_STATE_ERROR) {
                (void)aichat_app_dispatch(s_aichat_app, AICHAT_EVENT_TRANSPORT_ERROR);
            }
            break;
        case AICHAT_UI_EVENT_TEXT:
            (void)aichat_app_add_message(s_aichat_app,
                event.role == ESP_XIAOZHI_CHAT_TEXT_ROLE_USER
                    ? AICHAT_MESSAGE_USER : AICHAT_MESSAGE_AI, event.text);
            break;
        case AICHAT_UI_EVENT_TTS_START:
            /** Accept server speech before the delayed local end-of-speech event. */
            if (state == AICHAT_STATE_WAITING_RESPONSE ||
                state == AICHAT_STATE_LISTENING) {
                aichat_ui_set_uplink_enabled(false);
                if (aichat_app_dispatch(s_aichat_app, AICHAT_EVENT_TTS_START) !=
                    AICHAT_APP_RESULT_OK) {
                    ESP_LOGW("AIChatUI", "TTS start state transition rejected from %s",
                             aichat_state_name(state));
                }
            }
            break;
        case AICHAT_UI_EVENT_TTS_STOP:
            if (state == AICHAT_STATE_SPEAKING ||
                state == AICHAT_STATE_WAITING_RESPONSE) {
                if (aichat_app_dispatch(s_aichat_app, AICHAT_EVENT_TTS_STOP) !=
                    AICHAT_APP_RESULT_OK) {
                    break;
                }
                const esp_err_t ret =
                    aichat_xiaozhi_send_start_listening(s_aichat_xiaozhi);
                if (ret != ESP_OK) {
                    ESP_LOGW("AIChatUI", "TTS re-listen request failed: %s",
                             esp_err_to_name(ret));
                    (void)aichat_app_dispatch(s_aichat_app,
                                              AICHAT_EVENT_TRANSPORT_ERROR);
                } else {
                    aichat_ui_set_uplink_enabled(true);
                }
            }
            break;
        case AICHAT_UI_EVENT_VAD_END:
            if (state == AICHAT_STATE_LISTENING) {
                aichat_ui_set_uplink_enabled(false);
                const esp_err_t ret = aichat_xiaozhi_send_stop_listening(s_aichat_xiaozhi);
                (void)aichat_app_dispatch(s_aichat_app, AICHAT_EVENT_VAD_END);
                if (ret != ESP_OK) {
                    ESP_LOGW("AIChatUI", "VAD stop request failed: %s",
                             esp_err_to_name(ret));
                }
            }
            break;
        case AICHAT_UI_EVENT_WAKEUP:
            if (state == AICHAT_STATE_IDLE && aichat_xiaozhi_is_connected(s_aichat_xiaozhi)) {
                if (!aichat_xiaozhi_is_session_ready(s_aichat_xiaozhi)) {
                    const esp_err_t open_ret = aichat_xiaozhi_open_audio(s_aichat_xiaozhi);
                    if (open_ret != ESP_OK) {
                        ESP_LOGW("AIChatUI", "WakeWord audio re-arm failed: %s",
                                 esp_err_to_name(open_ret));
                        (void)aichat_app_dispatch(s_aichat_app,
                                                  AICHAT_EVENT_TRANSPORT_ERROR);
                        break;
                    }
                }
                (void)aichat_app_dispatch(s_aichat_app, AICHAT_EVENT_WAKE_WORD);
                const esp_err_t wake_ret = aichat_xiaozhi_send_wake_word(
                    s_aichat_xiaozhi, AICHAT_XIAOZHI_WAKE_WORD);
                const esp_err_t listen_ret = aichat_xiaozhi_send_start_listening(
                    s_aichat_xiaozhi);
                if (wake_ret != ESP_OK || listen_ret != ESP_OK) {
                    ESP_LOGW("AIChatUI", "WakeWord request failed: wake=%s listen=%s",
                             esp_err_to_name(wake_ret), esp_err_to_name(listen_ret));
                    (void)aichat_app_dispatch(s_aichat_app, AICHAT_EVENT_TRANSPORT_ERROR);
                } else {
                    (void)aichat_app_dispatch(s_aichat_app,
                                              AICHAT_EVENT_AUDIO_CHANNEL_OPENED);
                    aichat_ui_set_uplink_enabled(true);
                }
            } else if (state == AICHAT_STATE_LISTENING ||
                       state == AICHAT_STATE_WAITING_RESPONSE ||
                       state == AICHAT_STATE_SPEAKING) {
                ESP_LOGI("AIChatUI", "WakeWord interrupts active conversation state=%s",
                         aichat_state_name(state));
                aichat_ui_set_uplink_enabled(false);
                const esp_err_t abort_ret = aichat_xiaozhi_abort_speaking(s_aichat_xiaozhi);
                const esp_err_t playback_ret = aichat_xiaozhi_interrupt_playback(
                    s_aichat_xiaozhi);
                const esp_err_t listen_ret = aichat_xiaozhi_send_start_listening(
                    s_aichat_xiaozhi);
                if (abort_ret != ESP_OK || playback_ret != ESP_OK || listen_ret != ESP_OK) {
                    ESP_LOGW("AIChatUI", "WakeWord interrupt failed: abort=%s playback=%s listen=%s",
                             esp_err_to_name(abort_ret), esp_err_to_name(playback_ret),
                             esp_err_to_name(listen_ret));
                    (void)aichat_app_dispatch(s_aichat_app, AICHAT_EVENT_TRANSPORT_ERROR);
                } else {
                    (void)aichat_app_dispatch(s_aichat_app,
                                              AICHAT_EVENT_WAKE_WORD_INTERRUPT);
                    aichat_ui_set_uplink_enabled(true);
                }
            }
            break;
        case AICHAT_UI_EVENT_WAKEUP_END:
            /** Handle the local confirmation after the sleep request. */
            ESP_LOGI("AIChatUI", "Local WakeNet session ended");
            break;
        default:
            break;
        }
    }
    aichat_ui_render();
}

static void aichat_ui_render(void)
{
    if (s_aichat_view != NULL) {
        (void)aichat_view_render(s_aichat_view);
    }
}

static void aichat_ui_set_binding_notice(const aichat_xiaozhi_status_t *status,
                                         bool transport_failure)
{
    if (s_aichat_view == NULL) {
        return;
    }
    char notice[384];
    notice[0] = '\0';
    if (status != NULL && status->binding == AICHAT_XIAOZHI_BINDING_REQUIRED) {
        if (status->activation_code[0] != '\0' && status->activation_message[0] != '\0') {
            (void)snprintf(notice, sizeof(notice),
                           L(DESKTOP_TEXT_AICHAT_BINDING_MESSAGE_CODE),
                           status->activation_message, status->activation_code);
        } else if (status->activation_code[0] != '\0') {
            (void)snprintf(notice, sizeof(notice),
                           L(DESKTOP_TEXT_AICHAT_BINDING_CODE),
                           status->activation_code);
        } else if (status->activation_message[0] != '\0') {
            (void)snprintf(notice, sizeof(notice),
                           L(DESKTOP_TEXT_AICHAT_BINDING_MESSAGE),
                           status->activation_message);
        } else {
            (void)snprintf(notice, sizeof(notice),
                           L(DESKTOP_TEXT_AICHAT_BINDING_REQUIRED));
        }
    } else if (transport_failure) {
        (void)snprintf(notice, sizeof(notice),
                       L(DESKTOP_TEXT_AICHAT_BINDING_TRANSPORT));
    }
    (void)aichat_view_set_notice(s_aichat_view, notice);
}

static void aichat_ui_intent_cb(aichat_view_intent_t intent, void *user_data)
{
    (void)user_data;
    if (s_aichat_app == NULL || s_aichat_xiaozhi == NULL) {
        return;
    }
    const aichat_state_t state = aichat_app_state(s_aichat_app);
    aichat_app_result_t result = AICHAT_APP_RESULT_OK;
    esp_err_t transport_ret = ESP_OK;
    switch (intent) {
    case AICHAT_VIEW_INTENT_LISTEN:
        if (state == AICHAT_STATE_LISTENING) {
            aichat_ui_set_uplink_enabled(false);
            transport_ret = aichat_xiaozhi_send_stop_listening(s_aichat_xiaozhi);
            result = aichat_app_dispatch(s_aichat_app, AICHAT_EVENT_STOP_LISTENING);
        } else if (state == AICHAT_STATE_SPEAKING ||
                   state == AICHAT_STATE_WAITING_RESPONSE) {
            aichat_ui_set_uplink_enabled(false);
            transport_ret = aichat_xiaozhi_abort_speaking(s_aichat_xiaozhi);
            if (transport_ret == ESP_OK) {
                transport_ret = aichat_xiaozhi_interrupt_playback(s_aichat_xiaozhi);
            }
            if (transport_ret == ESP_OK) {
                transport_ret = aichat_xiaozhi_send_start_listening(s_aichat_xiaozhi);
            }
            result = aichat_app_dispatch(s_aichat_app, AICHAT_EVENT_WAKE_WORD_INTERRUPT);
            if (result == AICHAT_APP_RESULT_OK && transport_ret == ESP_OK) {
                aichat_ui_set_uplink_enabled(true);
            }
        } else if (state == AICHAT_STATE_IDLE &&
                   aichat_xiaozhi_is_connected(s_aichat_xiaozhi)) {
            if (!aichat_xiaozhi_is_session_ready(s_aichat_xiaozhi)) {
                transport_ret = aichat_xiaozhi_open_audio(s_aichat_xiaozhi);
            }
            if (transport_ret == ESP_OK) {
                result = aichat_app_dispatch(s_aichat_app, AICHAT_EVENT_START_LISTENING);
            }
            if (result == AICHAT_APP_RESULT_OK && transport_ret == ESP_OK) {
                transport_ret = aichat_xiaozhi_send_start_listening(s_aichat_xiaozhi);
            }
            if (result == AICHAT_APP_RESULT_OK && transport_ret == ESP_OK) {
                aichat_ui_set_uplink_enabled(true);
            }
        } else {
            result = AICHAT_APP_RESULT_INVALID_STATE;
        }
        break;
    case AICHAT_VIEW_INTENT_STOP:
        aichat_ui_set_uplink_enabled(false);
        transport_ret = aichat_xiaozhi_send_stop_listening(s_aichat_xiaozhi);
        if (state == AICHAT_STATE_LISTENING) {
            result = aichat_app_dispatch(s_aichat_app, AICHAT_EVENT_STOP_LISTENING);
        }
        break;
    case AICHAT_VIEW_INTENT_RETRY:
        result = aichat_app_dispatch(s_aichat_app, AICHAT_EVENT_RETRY);
        if (result == AICHAT_APP_RESULT_OK) {
            aichat_ui_set_binding_notice(NULL, false);
            if (s_aichat_audio != NULL && !aichat_audio_gmf_is_running(s_aichat_audio)) {
                transport_ret = aichat_audio_gmf_start(s_aichat_audio);
            }
            (void)aichat_xiaozhi_stop(s_aichat_xiaozhi);
            if (transport_ret == ESP_OK) {
                transport_ret = aichat_xiaozhi_start(s_aichat_xiaozhi);
            }
            if (transport_ret == ESP_OK) {
                result = aichat_app_dispatch(s_aichat_app, AICHAT_EVENT_STARTUP_READY);
            }
        }
        break;
    case AICHAT_VIEW_INTENT_CLEAR:
        result = aichat_app_clear_history(s_aichat_app);
        break;
    default:
        result = AICHAT_APP_RESULT_INVALID_ARGUMENT;
        break;
    }
    if (transport_ret != ESP_OK || result != AICHAT_APP_RESULT_OK) {
        ESP_LOGW("AIChatUI", "intent failed intent=%d transport=%s app=%d",
                 intent, esp_err_to_name(transport_ret), result);
        if (state != AICHAT_STATE_ERROR && state != AICHAT_STATE_STOPPING) {
            (void)aichat_app_dispatch(s_aichat_app, AICHAT_EVENT_TRANSPORT_ERROR);
        }
        s_host->show_toast(L(DESKTOP_TEXT_AICHAT_ERROR));
    }
    aichat_ui_render();
}

static void quiesce_aichat_ui(void)
{
    s_aichat_accept_events = false;
    if (s_aichat_poll_timer != NULL) {
        lv_timer_delete(s_aichat_poll_timer);
        s_aichat_poll_timer = NULL;
    }
}

static void release_aichat_services(void *context)
{
    (void)context;
    if (s_aichat_audio != NULL) {
        (void)aichat_audio_gmf_stop(s_aichat_audio);
        aichat_audio_gmf_destroy(s_aichat_audio);
        s_aichat_audio = NULL;
    }
    if (s_aichat_xiaozhi != NULL) {
        aichat_xiaozhi_destroy(s_aichat_xiaozhi);
        s_aichat_xiaozhi = NULL;
    }
    if (s_aichat_playback != NULL) {
        aichat_audio_playback_destroy(s_aichat_playback);
        s_aichat_playback = NULL;
    }
    if (s_aichat_event_queue != NULL) {
        vQueueDelete(s_aichat_event_queue);
        s_aichat_event_queue = NULL;
    }
    if (s_aichat_app != NULL) {
        const aichat_state_t state = aichat_app_state(s_aichat_app);
        if (state != AICHAT_STATE_CLOSED && state != AICHAT_STATE_STOPPING) {
            (void)aichat_app_dispatch(s_aichat_app, AICHAT_EVENT_UI_CLOSE);
        }
        if (aichat_app_state(s_aichat_app) == AICHAT_STATE_STOPPING) {
            (void)aichat_app_dispatch(s_aichat_app, AICHAT_EVENT_SHUTDOWN_COMPLETE);
        }
        aichat_app_destroy(s_aichat_app);
        s_aichat_app = NULL;
    }
}

static void close_aichat_view(void)
{
    if (s_aichat_view != NULL) {
        aichat_view_destroy(s_aichat_view);
        s_aichat_view = NULL;
    }
    s_aichat_app_open = false;
}

static void aichat_ui_cleanup(void)
{
    quiesce_aichat_ui();
    release_aichat_services(NULL);
    close_aichat_view();
}

static bool prepare_aichat_close(void)
{
    if (!s_aichat_close_work.started && !s_aichat_app_open && s_aichat_audio == NULL && s_aichat_xiaozhi == NULL &&
        s_aichat_playback == NULL && s_aichat_event_queue == NULL && s_aichat_app == NULL) {
        return true;
    }
    if (!s_aichat_close_work.started) {
        quiesce_aichat_ui();
    }
    return desktop_app_close_work_poll(&s_aichat_close_work, release_aichat_services, NULL);
}

static bool open_app(const desktop_app_host_t *host)
{
    s_host = host;
    const esp_err_t music_ret = music_player_service_return_home();
    if (music_ret != ESP_OK && music_ret != ESP_ERR_INVALID_STATE) {
        ESP_LOGW("AIChatUI", "Music handoff failed before AIChat open: %s",
                 esp_err_to_name(music_ret));
        s_host->show_toast(L(DESKTOP_TEXT_AICHAT_ERROR));
        return false;
    }
    ESP_LOGI("AIChatUI", "audio ownership handoff: Music -> AIChat");

    s_aichat_event_queue = xQueueCreate(16U, sizeof(aichat_ui_event_t));
    s_aichat_accept_events = s_aichat_event_queue != NULL;
    if (s_aichat_event_queue == NULL ||
        aichat_app_create(&s_aichat_app) != AICHAT_APP_RESULT_OK ||
        aichat_app_dispatch(s_aichat_app, AICHAT_EVENT_UI_OPEN) != AICHAT_APP_RESULT_OK) {
        aichat_ui_cleanup();
        s_host->show_toast(L(DESKTOP_TEXT_AICHAT_ERROR));
        return false;
    }
    s_aichat_view = aichat_view_create(host->body, s_aichat_app,
                                       aichat_ui_intent_cb, NULL);
    if (s_aichat_view == NULL) {
        aichat_ui_cleanup();
        s_host->show_toast(L(DESKTOP_TEXT_AICHAT_ERROR));
        return false;
    }
    s_aichat_app_open = true;
    aichat_ui_render();

    s_aichat_audio = aichat_audio_gmf_create(aichat_audio_pcm_cb,
                                             aichat_audio_afe_cb, NULL);
    s_aichat_playback = aichat_audio_playback_create();
    s_aichat_xiaozhi = aichat_xiaozhi_create(NULL, aichat_xiaozhi_event_cb, NULL);
    if (s_aichat_audio == NULL || s_aichat_playback == NULL || s_aichat_xiaozhi == NULL ||
        aichat_xiaozhi_set_playback(s_aichat_xiaozhi, s_aichat_playback) != ESP_OK ||
        aichat_audio_gmf_start(s_aichat_audio) != ESP_OK) {
        ESP_LOGE("AIChatUI", "AIChat audio startup failed");
        (void)aichat_app_dispatch(s_aichat_app, AICHAT_EVENT_STARTUP_FAILED);
        aichat_ui_render();
        aichat_ui_cleanup();
        s_host->show_toast(L(DESKTOP_TEXT_AICHAT_ERROR));
        return false;
    }
    s_aichat_poll_timer = lv_timer_create(aichat_ui_poll_cb, 100, NULL);
    if (s_aichat_poll_timer == NULL) {
        ESP_LOGE("AIChatUI", "Failed to create AIChat event poll timer");
        (void)aichat_app_dispatch(s_aichat_app, AICHAT_EVENT_STARTUP_FAILED);
        aichat_ui_render();
        return true;
    }
    aichat_xiaozhi_status_t xiaozhi_status = {0};
    const esp_err_t ret = aichat_xiaozhi_start(s_aichat_xiaozhi);
    (void)aichat_xiaozhi_get_status(s_aichat_xiaozhi, &xiaozhi_status);
    if (ret != ESP_OK) {
        ESP_LOGE("AIChatUI", "Xiaozhi unavailable: ret=%s binding=%d configured=%d code=%s message=%s",
                 esp_err_to_name(ret), xiaozhi_status.binding, xiaozhi_status.configured,
                 xiaozhi_status.activation_code, xiaozhi_status.activation_message);
        (void)aichat_app_dispatch(s_aichat_app, AICHAT_EVENT_STARTUP_FAILED);
        /** Stop audio processing when session initialization fails. */
        aichat_ui_set_uplink_enabled(false);
        if (s_aichat_audio != NULL) {
            (void)aichat_audio_gmf_stop(s_aichat_audio);
        }
        aichat_ui_set_binding_notice(&xiaozhi_status, false);
        aichat_ui_render();
        if (xiaozhi_status.binding == AICHAT_XIAOZHI_BINDING_REQUIRED) {
            s_host->show_toast(L(DESKTOP_TEXT_AICHAT_BINDING_REQUIRED));
        } else {
            s_host->show_toast(L(DESKTOP_TEXT_AICHAT_ERROR));
        }
        return true;
    }
    ESP_LOGI("AIChatUI", "Xiaozhi bound; waiting for transport connection");
    if (aichat_app_dispatch(s_aichat_app, AICHAT_EVENT_STARTUP_READY) !=
        AICHAT_APP_RESULT_OK) {
        aichat_ui_cleanup();
        s_host->show_toast(L(DESKTOP_TEXT_AICHAT_ERROR));
        return false;
    }
    aichat_ui_render();
    return true;
}

DESKTOP_APP_ICON_DECLARE(img_aichat);

DESKTOP_APP_REGISTER(aichat) = {
    .key = "aichat",
    .title_key = DESKTOP_TEXT_APP_AICHAT,
    .caption_key = DESKTOP_TEXT_APP_AICHAT,
    .icon_key = DESKTOP_TEXT_APP_AICHAT,
    .subtitle_key = DESKTOP_TEXT_AICHAT_SUBTITLE,
    .icon = DESKTOP_APP_ICON(img_aichat),
    .color_hex = 0x147EFB,
    DESKTOP_APP_THEMED_CANVAS(0xDCE8F5, MONITOR_SCREEN),
    .order = 11,
    .open = open_app,
    .prepare_close = prepare_aichat_close,
    .close = close_aichat_view,
};
