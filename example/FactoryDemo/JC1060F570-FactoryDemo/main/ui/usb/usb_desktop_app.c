#include "desktop_app.h"
#include "desktop_app_close_work.h"

#include <pthread.h>
#include <stdio.h>
#include <inttypes.h>
#include <string.h>
#include "desktop_font.h"
#include "esp_log.h"
#include "desktop_theme.h"
#include "usb_msc_device.h"
#include "usb_msc_host.h"
#include "usb_stick_app.h"
#include "usb_storage_controller.h"

#define L(key) desktop_language_lookup(key)

static const desktop_app_host_t *s_host;
static const char *const USB_UI_TAG = "USBStickUI";

static const char *usb_ui_role_name(usb_storage_role_t role)
{
    return role == USB_STORAGE_ROLE_DEVICE ? "device" :
           role == USB_STORAGE_ROLE_HOST ? "host" : "none";
}

static const char *usb_ui_intent_name(usb_stick_ui_intent_kind_t kind)
{
    switch (kind) {
    case USB_STICK_UI_INTENT_SELECT_DEVICE: return "role-device";
    case USB_STICK_UI_INTENT_SELECT_HOST: return "role-host";
    case USB_STICK_UI_INTENT_START: return "start";
    case USB_STICK_UI_INTENT_READ: return "read";
    case USB_STICK_UI_INTENT_WRITE: return "write";
    case USB_STICK_UI_INTENT_STOP: return "stop";
    case USB_STICK_UI_INTENT_CLOSE: return "close";
    default: return "unknown";
    }
}

static lv_timer_t *s_usb_poll_timer;
static usb_stick_app_t *s_usb_page;
static usb_storage_controller_t *s_usb_controller;
static usb_storage_role_t s_usb_selected_role = USB_STORAGE_ROLE_HOST;
static bool s_usb_app_open;
static desktop_language_t s_usb_saved_language = DESKTOP_LANGUAGE_ENGLISH;
static bool s_usb_language_overridden;
static bool s_usb_msc_session_started;
typedef struct {
    usb_msc_device_handle_t handle;
    usb_storage_backend_event_cb_t callback;
    void *callback_arg;
    uint32_t generation;
    bool initialized;
} usb_ui_device_backend_t;

typedef struct {
    usb_storage_backend_event_cb_t callback;
    void *callback_arg;
    uint32_t generation;
    bool initialized;
    bool media_present;
    bool mounted;
} usb_ui_host_backend_t;

static usb_ui_device_backend_t s_usb_device_backend;
static usb_ui_host_backend_t s_usb_host_backend;
static pthread_mutex_t s_usb_notification_mutex = PTHREAD_MUTEX_INITIALIZER;
static usb_storage_controller_notification_t s_usb_notification;
static bool s_usb_notification_valid;

static void usb_ui_intent_cb(const usb_stick_ui_intent_t *intent, void *user_data);
static void usb_ui_render_current(void);

static void usb_ui_rebind_fonts(void)
{
    s_host->refresh_fonts();
    usb_stick_app_refresh_fonts(s_usb_page);
}

static void usb_ui_set_usb_header_language(void)
{
    if (s_host->title != NULL) {
        lv_label_set_text(s_host->title, L(DESKTOP_TEXT_APP_USBSTICK));
    }
    if (s_host->subtitle != NULL) {
        lv_label_set_text(s_host->subtitle, L(DESKTOP_TEXT_USB_SUBTITLE));
    }
}

static bool usb_ui_prepare_msc_start(void)
{
    if (!s_usb_language_overridden) {
        s_usb_saved_language = desktop_language_current();
        s_usb_language_overridden = true;
    }
    (void)desktop_language_select(DESKTOP_LANGUAGE_ENGLISH);
    desktop_font_prepare_for_sd_unmount();
    usb_ui_rebind_fonts();
    usb_ui_set_usb_header_language();

    const esp_err_t result = desktop_font_release_sd_resources();
    ESP_LOGI(USB_UI_TAG, "font-sd-release result=%s", esp_err_to_name(result));
    return result == ESP_OK;
}

static void usb_ui_restore_msc_resources(void)
{
    if (!s_usb_language_overridden) {
        return;
    }
    desktop_font_init();
    desktop_language_t language = s_usb_saved_language;
    if (language == DESKTOP_LANGUAGE_CHINESE && !desktop_font_has_chinese()) {
        language = DESKTOP_LANGUAGE_ENGLISH;
    }
    if (!desktop_language_select(language)) {
        language = DESKTOP_LANGUAGE_ENGLISH;
        (void)desktop_language_select(language);
    }
    usb_ui_rebind_fonts();
    usb_ui_set_usb_header_language();
    s_usb_language_overridden = false;
    s_usb_msc_session_started = false;
    ESP_LOGI(USB_UI_TAG, "font-language-restored language=%s",
             language == DESKTOP_LANGUAGE_CHINESE ? "chinese" : "english");
}

static void usb_ui_restore_msc_resources_if_idle(void)
{
    if (!s_usb_msc_session_started || s_usb_controller == NULL) {
        return;
    }
    usb_storage_controller_snapshot_t snapshot;
    if (usb_storage_controller_get_snapshot(s_usb_controller, &snapshot) !=
        USB_STORAGE_CONTROLLER_OK) {
        return;
    }
    if (snapshot.generation == 0U || snapshot.state.lifecycle != USB_STORAGE_LIFECYCLE_IDLE ||
        snapshot.backend_active || snapshot.mounted) {
        return;
    }
    usb_ui_restore_msc_resources();
}

typedef struct {
    usb_storage_backend_event_cb_t callback;
    void *callback_arg;
    uint32_t generation;
} usb_ui_backend_call_t;

static void usb_ui_emit_backend_event(const usb_ui_backend_call_t *call,
                                      usb_storage_role_t role,
                                      usb_storage_backend_event_kind_t kind,
                                      usb_storage_operation_t operation,
                                      int result)
{
    if (call == NULL || call->callback == NULL) {
        return;
    }
    const usb_storage_backend_event_t event = {
        .kind = kind,
        .role = role,
        .operation = operation,
        .generation = call->generation,
        .result = result,
    };
    ESP_LOGI(USB_UI_TAG, "backend-event role=%s generation=%u kind=%d operation=%d result=%d",
             usb_ui_role_name(role), (unsigned int)call->generation, (int)kind, (int)operation, result);
    call->callback(&event, call->callback_arg);
}

static void usb_ui_device_event_cb(const usb_msc_device_event_t *event, void *arg)
{
    usb_ui_device_backend_t *backend = (usb_ui_device_backend_t *)arg;
    if (event != NULL) {
        ESP_LOGI(USB_UI_TAG, "device-event generation=%u kind=%d lifecycle=%d attached=%d error=%d",
                 (unsigned int)event->generation, (int)event->kind, (int)event->lifecycle,
                 event->attached, (int)event->error);
    }
    if (backend == NULL || event == NULL || backend->callback == NULL) {
        ESP_LOGW(USB_UI_TAG, "device-event dropped callback-present=%d",
                 backend != NULL && backend->callback != NULL);
        return;
    }
    const usb_ui_backend_call_t call = {
        .callback = backend->callback,
        .callback_arg = backend->callback_arg,
        .generation = backend->generation,
    };
    if (event->kind == USB_MSC_DEVICE_EVENT_ERROR ||
        event->kind == USB_MSC_DEVICE_EVENT_MOUNT_FAILED) {
        usb_ui_emit_backend_event(&call, USB_STORAGE_ROLE_DEVICE,
                                  USB_STORAGE_BACKEND_EVENT_FAILED,
                                  USB_STORAGE_OPERATION_NONE, (int)event->error);
    }
}

static int usb_ui_device_start(void *context, usb_storage_role_t role, uint32_t generation,
                               usb_storage_backend_event_cb_t callback, void *callback_arg)
{
    (void)role;
    usb_ui_device_backend_t *backend = (usb_ui_device_backend_t *)context;
    if (backend == NULL || backend->handle == NULL) {
        return -1;
    }
    backend->callback = callback;
    backend->callback_arg = callback_arg;
    backend->generation = generation;
    ESP_LOGI(USB_UI_TAG, "device-start role=device generation=%u", (unsigned int)generation);
    const esp_err_t result = usb_msc_device_start(backend->handle);
    ESP_LOGI(USB_UI_TAG, "device-start-result role=device generation=%u result=%s",
             (unsigned int)generation, esp_err_to_name(result));
    if (result != ESP_OK) {
        return (int)result;
    }
    const usb_ui_backend_call_t call = {callback, callback_arg, generation};
    usb_ui_emit_backend_event(&call, USB_STORAGE_ROLE_DEVICE,
                              USB_STORAGE_BACKEND_EVENT_STARTED,
                              USB_STORAGE_OPERATION_NONE, 0);
    return 0;
}

static int usb_ui_device_stop(void *context, usb_storage_role_t role, uint32_t generation)
{
    (void)role;
    usb_ui_device_backend_t *backend = (usb_ui_device_backend_t *)context;
    if (backend == NULL || backend->handle == NULL) {
        return -1;
    }
    ESP_LOGI(USB_UI_TAG, "device-stop role=device generation=%u", (unsigned int)generation);
    const esp_err_t result = usb_msc_device_stop(backend->handle);
    ESP_LOGI(USB_UI_TAG, "device-stop-result role=device generation=%u result=%s",
             (unsigned int)generation, esp_err_to_name(result));
    if (result == ESP_OK) {
        const usb_ui_backend_call_t call = {backend->callback, backend->callback_arg, generation};
        usb_ui_emit_backend_event(&call, USB_STORAGE_ROLE_DEVICE,
                                  USB_STORAGE_BACKEND_EVENT_STOP_COMPLETE,
                                  USB_STORAGE_OPERATION_NONE, 0);
    }
    return (int)result;
}

static int usb_ui_host_start(void *context, usb_storage_role_t role, uint32_t generation,
                             usb_storage_backend_event_cb_t callback, void *callback_arg)
{
    (void)role;
    usb_ui_host_backend_t *backend = (usb_ui_host_backend_t *)context;
    if (backend == NULL || !backend->initialized) {
        return -1;
    }
    backend->callback = callback;
    backend->callback_arg = callback_arg;
    backend->generation = generation;
    backend->media_present = false;
    backend->mounted = false;
    ESP_LOGI(USB_UI_TAG, "host-start role=host generation=%u", (unsigned int)generation);
    const esp_err_t result = usb_msc_host_start();
    ESP_LOGI(USB_UI_TAG, "host-start-result role=host generation=%u result=%s",
             (unsigned int)generation, esp_err_to_name(result));
    if (result != ESP_OK) {
        return (int)result;
    }
    const usb_ui_backend_call_t call = {callback, callback_arg, generation};
    usb_ui_emit_backend_event(&call, USB_STORAGE_ROLE_HOST,
                              USB_STORAGE_BACKEND_EVENT_STARTED,
                              USB_STORAGE_OPERATION_NONE, 0);
    return 0;
}

static int usb_ui_host_stop(void *context, usb_storage_role_t role, uint32_t generation)
{
    (void)role;
    usb_ui_host_backend_t *backend = (usb_ui_host_backend_t *)context;
    if (backend == NULL || !backend->initialized) {
        return -1;
    }
    ESP_LOGI(USB_UI_TAG, "host-stop role=host generation=%u", (unsigned int)generation);
    const esp_err_t result = usb_msc_host_stop();
    ESP_LOGI(USB_UI_TAG, "host-stop-result role=host generation=%u result=%s",
             (unsigned int)generation, esp_err_to_name(result));
    if (result == ESP_OK) {
        backend->media_present = false;
        backend->mounted = false;
        const usb_ui_backend_call_t call = {backend->callback, backend->callback_arg, generation};
        usb_ui_emit_backend_event(&call, USB_STORAGE_ROLE_HOST,
                                  USB_STORAGE_BACKEND_EVENT_STOP_COMPLETE,
                                  USB_STORAGE_OPERATION_NONE, 0);
    }
    return (int)result;
}

static int usb_ui_host_probe(void *context, uint32_t generation,
                             usb_storage_operation_t operation)
{
    usb_ui_host_backend_t *backend = (usb_ui_host_backend_t *)context;
    ESP_LOGI(USB_UI_TAG, "host-%s role=host generation=%u",
             operation == USB_STORAGE_OPERATION_READ ? "read" : "write",
             (unsigned int)generation);
    if (backend == NULL || !backend->initialized) {
        return -1;
    }
    const esp_err_t result = operation == USB_STORAGE_OPERATION_READ
                                 ? usb_msc_host_read_capacity()
                                 : usb_msc_host_write_hello_world();
    ESP_LOGI(USB_UI_TAG, "host-%s-result role=host generation=%u result=%s",
             operation == USB_STORAGE_OPERATION_READ ? "read" : "write",
             (unsigned int)generation, esp_err_to_name(result));
    const usb_ui_backend_call_t call = {
        .callback = backend->callback,
        .callback_arg = backend->callback_arg,
        .generation = generation,
    };
    usb_ui_emit_backend_event(&call, USB_STORAGE_ROLE_HOST,
                              USB_STORAGE_BACKEND_EVENT_OPERATION_COMPLETE,
                              operation, (int)result);
    return (int)result;
}

static int usb_ui_host_read(void *context, uint32_t generation)
{
    return usb_ui_host_probe(context, generation, USB_STORAGE_OPERATION_READ);
}

static int usb_ui_host_write(void *context, uint32_t generation)
{
    return usb_ui_host_probe(context, generation, USB_STORAGE_OPERATION_WRITE);
}

static void usb_ui_controller_notify(const usb_storage_controller_notification_t *notification,
                                     void *arg)
{
    (void)arg;
    if (notification == NULL) {
        ESP_LOGW(USB_UI_TAG, "controller-notify dropped null notification");
        return;
    }
    ESP_LOGI(USB_UI_TAG, "controller-notify role=%s generation=%u kind=%d lifecycle=%d result=%d",
             usb_ui_role_name(notification->role), (unsigned int)notification->generation,
             (int)notification->kind, (int)notification->state.lifecycle, notification->result);
    (void)pthread_mutex_lock(&s_usb_notification_mutex);
    s_usb_notification = *notification;
    s_usb_notification_valid = true;
    (void)pthread_mutex_unlock(&s_usb_notification_mutex);
}

static bool usb_ui_backend_init(void)
{
    if (!s_usb_device_backend.initialized) {
        usb_msc_device_config_t config = USB_MSC_DEVICE_CONFIG_DEFAULT();
        config.event_callback = usb_ui_device_event_cb;
        config.callback_arg = &s_usb_device_backend;
        const esp_err_t result = usb_msc_device_init(&config, &s_usb_device_backend.handle);
        ESP_LOGI(USB_UI_TAG, "backend-init role=device result=%s", esp_err_to_name(result));
        if (result != ESP_OK) {
            return false;
        }
        s_usb_device_backend.initialized = true;
    }
    if (!s_usb_host_backend.initialized) {
        const esp_err_t result = usb_msc_host_init();
        ESP_LOGI(USB_UI_TAG, "backend-init role=host result=%s", esp_err_to_name(result));
        if (result != ESP_OK) {
            (void)usb_msc_device_deinit(s_usb_device_backend.handle);
            memset(&s_usb_device_backend, 0, sizeof(s_usb_device_backend));
            return false;
        }
        s_usb_host_backend.initialized = true;
    }
    return true;
}

static void usb_ui_backend_deinit(void)
{
    if (s_usb_host_backend.initialized) {
        (void)usb_msc_host_deinit();
        memset(&s_usb_host_backend, 0, sizeof(s_usb_host_backend));
    }
    if (s_usb_device_backend.initialized) {
        (void)usb_msc_device_deinit(s_usb_device_backend.handle);
        memset(&s_usb_device_backend, 0, sizeof(s_usb_device_backend));
    }
}

static bool usb_ui_controller_create(void)
{
    if (!usb_ui_backend_init()) {
        ESP_LOGE(USB_UI_TAG, "backend-init result=failed");
        return false;
    }
    ESP_LOGI(USB_UI_TAG, "backend-init result=ok");
    const usb_storage_controller_config_t config = {
        .device = {
            .context = &s_usb_device_backend,
            .start = usb_ui_device_start,
            .stop = usb_ui_device_stop,
            .read = NULL,
            .write = NULL,
        },
        .host = {
            .context = &s_usb_host_backend,
            .start = usb_ui_host_start,
            .stop = usb_ui_host_stop,
            .read = usb_ui_host_read,
            .write = usb_ui_host_write,
        },
        .notify = usb_ui_controller_notify,
        .notify_arg = NULL,
        .queue_capacity = 32U,
    };
    const usb_storage_controller_result_t result =
        usb_storage_controller_create(&config, &s_usb_controller);
    ESP_LOGI(USB_UI_TAG, "controller-init result=%s", usb_storage_controller_result_name(result));
    if (result != USB_STORAGE_CONTROLLER_OK) {
        usb_ui_backend_deinit();
        return false;
    }
    return true;
}

static usb_stick_ui_state_t usb_ui_state(usb_storage_lifecycle_t lifecycle)
{
    switch (lifecycle) {
    case USB_STORAGE_LIFECYCLE_STARTING:
        return USB_STICK_UI_STATE_STARTING;
    case USB_STORAGE_LIFECYCLE_ACTIVE:
    case USB_STORAGE_LIFECYCLE_BUSY:
        return USB_STICK_UI_STATE_ACTIVE;
    case USB_STORAGE_LIFECYCLE_STOPPING:
        return USB_STICK_UI_STATE_STOPPING;
    case USB_STORAGE_LIFECYCLE_ERROR:
        return USB_STICK_UI_STATE_FAILED;
    case USB_STORAGE_LIFECYCLE_IDLE:
    default:
        return USB_STICK_UI_STATE_IDLE;
    }
}

static usb_stick_ui_role_t usb_ui_role(usb_storage_role_t role)
{
    if (role == USB_STORAGE_ROLE_DEVICE) return USB_STICK_UI_ROLE_DEVICE;
    if (role == USB_STORAGE_ROLE_HOST) return USB_STICK_UI_ROLE_HOST;
    return USB_STICK_UI_ROLE_NONE;
}

static void usb_ui_render_notification(const usb_storage_controller_notification_t *notification)
{
    if (s_usb_page == NULL || notification == NULL) {
        return;
    }
    usb_storage_block_reason_t reason = USB_STORAGE_BLOCK_NONE;
    const bool can_close = usb_storage_can_close(&notification->state, &reason);
    if (notification->kind == USB_STORAGE_CONTROLLER_NOTIFICATION_CLOSE_BLOCKED) {
        reason = notification->block_reason;
    }
    usb_stick_ui_role_t role = usb_ui_role(notification->role);
    if (role == USB_STICK_UI_ROLE_NONE) {
        role = usb_ui_role(s_usb_selected_role);
    }
    char storage_info[96] = {0};
    if (role == USB_STICK_UI_ROLE_HOST && notification->mounted) {
        usb_msc_host_snapshot_t host_snapshot;
        if (usb_msc_host_get_snapshot(&host_snapshot) == ESP_OK && host_snapshot.capacity_valid) {
            (void)snprintf(storage_info, sizeof(storage_info),
                           "Total: %" PRIu64 " MiB  Free: %" PRIu64 " MiB",
                           host_snapshot.total_bytes / (1024U * 1024U),
                           host_snapshot.free_bytes / (1024U * 1024U));
        }
    }
    const usb_stick_ui_view_model_t model = {
        .generation = notification->generation,
        .role = role,
        .state = usb_ui_state(notification->state.lifecycle),
        .status = notification->state.last_error == USB_STORAGE_ERROR_NONE
                      ? (reason == USB_STORAGE_BLOCK_NONE ? "READY"
                                                           : usb_storage_block_reason_name(reason))
                      : usb_storage_error_name(notification->state.last_error),
        .storage_info = storage_info[0] == '\0' ? NULL : storage_info,
        .error = notification->state.last_error == USB_STORAGE_ERROR_NONE
                     ? NULL
                     : usb_storage_error_name(notification->state.last_error),
        .blocking_reason = reason == USB_STORAGE_BLOCK_NONE
                               ? NULL
                               : usb_storage_block_reason_name(reason),
        .media_mounted = notification->mounted,
        .operation_busy = notification->state.lifecycle == USB_STORAGE_LIFECYCLE_BUSY ||
                          notification->operation != USB_STORAGE_OPERATION_NONE,
        .permissions = {
            .select_device = notification->state.lifecycle == USB_STORAGE_LIFECYCLE_IDLE,
            .select_host = notification->state.lifecycle == USB_STORAGE_LIFECYCLE_IDLE,
            .start = notification->state.lifecycle == USB_STORAGE_LIFECYCLE_IDLE &&
                     s_usb_selected_role != USB_STORAGE_ROLE_NONE,
            .read = notification->state.lifecycle == USB_STORAGE_LIFECYCLE_ACTIVE &&
                    s_usb_selected_role == USB_STORAGE_ROLE_HOST && notification->mounted,
            .write = notification->state.lifecycle == USB_STORAGE_LIFECYCLE_ACTIVE &&
                     s_usb_selected_role == USB_STORAGE_ROLE_HOST && notification->mounted,
            .stop = notification->state.lifecycle != USB_STORAGE_LIFECYCLE_IDLE,
            .close = can_close,
        },
    };
    (void)usb_stick_app_render(s_usb_page, &model);
}

static bool usb_ui_read_notification(usb_storage_controller_notification_t *notification)
{
    bool valid;
    (void)pthread_mutex_lock(&s_usb_notification_mutex);
    valid = s_usb_notification_valid;
    if (valid && notification != NULL) {
        *notification = s_usb_notification;
    }
    (void)pthread_mutex_unlock(&s_usb_notification_mutex);
    return valid;
}

static void usb_ui_render_current(void)
{
    usb_storage_controller_notification_t notification;
    if (usb_ui_read_notification(&notification)) {
        usb_ui_render_notification(&notification);
        return;
    }
    if (s_usb_controller != NULL) {
        usb_storage_controller_snapshot_t snapshot;
        if (usb_storage_controller_get_snapshot(s_usb_controller, &snapshot) !=
            USB_STORAGE_CONTROLLER_OK) {
            return;
        }
        notification = (usb_storage_controller_notification_t) {
            .kind = USB_STORAGE_CONTROLLER_NOTIFICATION_STATE,
            .state = snapshot.state,
            .role = snapshot.active_role,
            .operation = snapshot.operation,
            .generation = snapshot.generation,
            .media_present = snapshot.media_present,
            .mounted = snapshot.mounted,
            .backend_active = snapshot.backend_active,
            .stop_requested = snapshot.stop_requested,
            .close_requested = snapshot.close_requested,
        };
        usb_ui_render_notification(&notification);
    }
}

static void usb_ui_poll_host_media(void)
{
    if (s_usb_controller == NULL || !s_usb_host_backend.initialized) {
        return;
    }
    usb_storage_controller_snapshot_t controller_snapshot;
    if (usb_storage_controller_get_snapshot(s_usb_controller, &controller_snapshot) !=
        USB_STORAGE_CONTROLLER_OK || controller_snapshot.active_role != USB_STORAGE_ROLE_HOST ||
        controller_snapshot.generation == 0U) {
        return;
    }
    usb_msc_host_snapshot_t host_snapshot;
    if (usb_msc_host_get_snapshot(&host_snapshot) != ESP_OK) {
        return;
    }
    const usb_ui_backend_call_t call = {
        .callback = s_usb_host_backend.callback,
        .callback_arg = s_usb_host_backend.callback_arg,
        .generation = controller_snapshot.generation,
    };
    if (host_snapshot.media_present && !s_usb_host_backend.media_present) {
        usb_ui_emit_backend_event(&call, USB_STORAGE_ROLE_HOST,
                                  USB_STORAGE_BACKEND_EVENT_MEDIA_ATTACHED,
                                  USB_STORAGE_OPERATION_NONE, 0);
    }
    if (host_snapshot.mounted && !s_usb_host_backend.mounted) {
        usb_ui_emit_backend_event(&call, USB_STORAGE_ROLE_HOST,
                                  USB_STORAGE_BACKEND_EVENT_MEDIA_MOUNTED,
                                  USB_STORAGE_OPERATION_MOUNT, 0);
    }
    s_usb_host_backend.media_present = host_snapshot.media_present;
    s_usb_host_backend.mounted = host_snapshot.mounted;
}

static desktop_app_close_work_t s_usb_close_work;
static usb_storage_controller_result_t s_usb_close_result;

static void release_usb_backend(void *controller)
{
    s_usb_close_result = usb_storage_controller_destroy(controller);
    if (s_usb_close_result == USB_STORAGE_CONTROLLER_OK) {
        usb_ui_backend_deinit();
    }
}

static bool usb_ui_prepare_close(void)
{
    if (!s_usb_app_open) {
        return true;
    }
    if (!s_usb_close_work.started) {
        usb_storage_controller_snapshot_t snapshot;
        if (usb_storage_controller_get_snapshot(s_usb_controller, &snapshot) !=
            USB_STORAGE_CONTROLLER_OK || snapshot.close_requested ||
            usb_storage_controller_request_close(s_usb_controller) != USB_STORAGE_CONTROLLER_OK) {
            return false;
        }
        if (s_usb_poll_timer != NULL) {
            lv_timer_pause(s_usb_poll_timer);
        }
    }
    if (!desktop_app_close_work_poll(&s_usb_close_work, release_usb_backend, s_usb_controller)) {
        if (!s_usb_close_work.started && s_usb_poll_timer != NULL) {
            lv_timer_resume(s_usb_poll_timer);
        }
        return false;
    }
    if (s_usb_close_result != USB_STORAGE_CONTROLLER_OK) {
        if (s_usb_poll_timer != NULL) {
            lv_timer_resume(s_usb_poll_timer);
        }
        return false;
    }
    s_usb_controller = NULL;
    return true;
}

static void usb_ui_close(void)
{
    if (!s_usb_app_open) {
        return;
    }
    usb_ui_restore_msc_resources();
    if (s_usb_poll_timer != NULL) {
        lv_timer_delete(s_usb_poll_timer);
        s_usb_poll_timer = NULL;
    }
    if (s_usb_page != NULL) {
        usb_stick_app_destroy(s_usb_page);
        s_usb_page = NULL;
    }
    (void)pthread_mutex_lock(&s_usb_notification_mutex);
    memset(&s_usb_notification, 0, sizeof(s_usb_notification));
    s_usb_notification_valid = false;
    (void)pthread_mutex_unlock(&s_usb_notification_mutex);
    s_usb_app_open = false;
}

static void usb_ui_poll_cb(lv_timer_t *timer)
{
    (void)timer;
    if (!s_usb_app_open) {
        return;
    }
    usb_ui_poll_host_media();
    usb_ui_restore_msc_resources_if_idle();
    usb_ui_render_current();
}

static void usb_ui_intent_cb(const usb_stick_ui_intent_t *intent, void *user_data)
{
    (void)user_data;
    if (intent == NULL || s_usb_controller == NULL) {
        return;
    }
    usb_storage_controller_snapshot_t snapshot;
    if (usb_storage_controller_get_snapshot(s_usb_controller, &snapshot) !=
        USB_STORAGE_CONTROLLER_OK) {
        ESP_LOGW(USB_UI_TAG, "intent dropped generation=%u reason=snapshot-unavailable",
                 (unsigned int)intent->generation);
        return;
    }
    if (intent->generation != 0U && intent->generation != snapshot.generation) {
        ESP_LOGW(USB_UI_TAG, "intent dropped generation=%u current-generation=%u reason=stale",
                 (unsigned int)intent->generation, (unsigned int)snapshot.generation);
        return;
    }
    ESP_LOGI(USB_UI_TAG, "intent=%s role=%s generation=%u", usb_ui_intent_name(intent->kind),
             usb_ui_role_name(s_usb_selected_role), (unsigned int)intent->generation);
    usb_storage_controller_result_t result = USB_STORAGE_CONTROLLER_OK;
    switch (intent->kind) {
    case USB_STICK_UI_INTENT_SELECT_DEVICE:
    case USB_STICK_UI_INTENT_SELECT_HOST:
        s_usb_selected_role = intent->role == USB_STICK_UI_ROLE_DEVICE
                                  ? USB_STORAGE_ROLE_DEVICE
                                  : USB_STORAGE_ROLE_HOST;
        ESP_LOGI(USB_UI_TAG, "role-selected role=%s generation=%u; selection only, START activates backend",
                 usb_ui_role_name(s_usb_selected_role), (unsigned int)intent->generation);
        usb_ui_render_current();
        return;
    case USB_STICK_UI_INTENT_START:
        ESP_LOGI(USB_UI_TAG, "start-request role=%s generation=%u; START activates backend",
                 usb_ui_role_name(s_usb_selected_role), (unsigned int)intent->generation);
        if (s_usb_selected_role == USB_STORAGE_ROLE_DEVICE ||
            s_usb_selected_role == USB_STORAGE_ROLE_HOST) {
            if (!usb_ui_prepare_msc_start()) {
                usb_ui_restore_msc_resources();
                s_host->show_toast(L(DESKTOP_TEXT_USB_SERVICE_UNAVAILABLE));
                return;
            }
        }
        result = usb_storage_controller_start(s_usb_controller, s_usb_selected_role);
        if (s_usb_selected_role == USB_STORAGE_ROLE_DEVICE ||
            s_usb_selected_role == USB_STORAGE_ROLE_HOST) {
            if (result == USB_STORAGE_CONTROLLER_OK || result == USB_STORAGE_CONTROLLER_BUSY) {
                s_usb_msc_session_started = true;
            } else {
                usb_ui_restore_msc_resources();
            }
        }
        break;
    case USB_STICK_UI_INTENT_READ:
        result = usb_storage_controller_read(s_usb_controller);
        break;
    case USB_STICK_UI_INTENT_WRITE:
        result = usb_storage_controller_write(s_usb_controller);
        break;
    case USB_STICK_UI_INTENT_STOP:
        result = usb_storage_controller_stop(s_usb_controller);
        break;
    case USB_STICK_UI_INTENT_CLOSE:
        s_host->request_close();
        return;
    default:
        return;
    }
    ESP_LOGI(USB_UI_TAG, "intent-result intent=%s role=%s generation=%u result=%s",
             usb_ui_intent_name(intent->kind), usb_ui_role_name(s_usb_selected_role),
             (unsigned int)intent->generation, usb_storage_controller_result_name(result));
    if (result != USB_STORAGE_CONTROLLER_OK && result != USB_STORAGE_CONTROLLER_BUSY) {
        s_host->show_toast(L(DESKTOP_TEXT_USB_SERVICE_UNAVAILABLE));
    }
}

static bool open_app(const desktop_app_host_t *host)
{
    s_host = host;
    ESP_LOGI(USB_UI_TAG, "page-open build role-default=host");
    s_usb_msc_session_started = false;
    s_usb_selected_role = USB_STORAGE_ROLE_HOST;
    if (!usb_ui_controller_create()) {
        s_host->show_toast(L(DESKTOP_TEXT_USB_SERVICE_UNAVAILABLE));
        return false;
    }
    s_usb_page = usb_stick_app_create(host->body, usb_ui_intent_cb, NULL);
    if (s_usb_page == NULL) {
        (void)usb_storage_controller_destroy(s_usb_controller);
        s_usb_controller = NULL;
        usb_ui_backend_deinit();
        s_host->show_toast(L(DESKTOP_TEXT_USB_SERVICE_UNAVAILABLE));
        return false;
    }
    s_usb_app_open = true;
    (void)pthread_mutex_lock(&s_usb_notification_mutex);
    memset(&s_usb_notification, 0, sizeof(s_usb_notification));
    s_usb_notification_valid = false;
    (void)pthread_mutex_unlock(&s_usb_notification_mutex);
    usb_ui_render_current();
    s_usb_poll_timer = lv_timer_create(usb_ui_poll_cb, 100, NULL);
    return true;
}

DESKTOP_APP_ICON_DECLARE(img_usbstick);

DESKTOP_APP_REGISTER(usbstick) = {
    .key = "usbstick",
    .title_key = DESKTOP_TEXT_APP_USBSTICK,
    .caption_key = DESKTOP_TEXT_APP_USBSTICK,
    .icon_key = DESKTOP_TEXT_APP_USBSTICK,
    .subtitle_key = DESKTOP_TEXT_USB_SUBTITLE,
    .icon = DESKTOP_APP_ICON(img_usbstick),
    .color_hex = 0x1F8A70,
    DESKTOP_APP_THEMED_CANVAS(0xDCE8F5, MONITOR_SCREEN),
    .order = 8,
    .open = open_app,
    .prepare_close = usb_ui_prepare_close,
    .close = usb_ui_close,
};
