#include "test_storage.h"
#include "sdkconfig.h"
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "esp_board_manager.h"
#if CONFIG_ESP_BOARD_DEV_FS_FAT_SUPPORT
#include "dev_fs_fat.h"
#endif
#include "esp_spiffs.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* Mounts and directory scans share the application's single worker. Only that
 * task may append to these buffers; other tasks retain the original log sink. */
#if CONFIG_ESP_BOARD_DEV_FS_FAT_SUPPORT
static struct {
    TaskHandle_t owner;
    vprintf_like_t previous;
    char line[256];
    char first_error[256];
    size_t used;
    unsigned escape;
} mount_log;
static portMUX_TYPE mount_log_lock = portMUX_INITIALIZER_UNLOCKED;

static void capture_char(char c)
{
    if (c == '\n') {
        mount_log.line[mount_log.used] = '\0';
        if (!mount_log.first_error[0] && mount_log.used >= 2 &&
            mount_log.line[0] == 'E' && mount_log.line[1] == ' ') {
            memcpy(mount_log.first_error, mount_log.line, mount_log.used + 1);
        }
        mount_log.used = 0;
        mount_log.escape = 0;
        return;
    }
    if (mount_log.escape) {
        if (mount_log.escape == 1 && c == '[') {
            mount_log.escape = 2;
        } else if (mount_log.escape == 1 || (c >= '@' && c <= '~')) {
            mount_log.escape = 0;
        }
        return;
    }
    if (c == '\033') {
        mount_log.escape = 1;
    } else if (c != '\r' && mount_log.used < sizeof(mount_log.line) - 1) {
        mount_log.line[mount_log.used++] = c;
    }
}

static int mount_vprintf(const char *format, va_list args)
{
    TaskHandle_t current = xTaskGetCurrentTaskHandle();
    portENTER_CRITICAL(&mount_log_lock);
    bool capture = mount_log.owner && mount_log.owner == current;
    vprintf_like_t previous = mount_log.previous;
    portEXIT_CRITICAL(&mount_log_lock);
    if (capture && !mount_log.first_error[0]) {
        char fragment[384];
        va_list copy;
        va_copy(copy, args);
        int length = vsnprintf(fragment, sizeof(fragment), format, copy);
        va_end(copy);
        if (length > 0) {
            for (size_t i = 0; i < sizeof(fragment) - 1 && fragment[i]; ++i) {
                capture_char(fragment[i]);
            }
            /* Log V1 can supply an entire long line in one call. */
            if ((size_t)length >= sizeof(fragment)) {
                capture_char('\n');
            }
        }
    }
    return previous(format, args);
}

static esp_err_t mount_sd(char *detail, size_t size)
{
    portENTER_CRITICAL(&mount_log_lock);
    if (mount_log.owner) {
        portEXIT_CRITICAL(&mount_log_lock);
        snprintf(detail, size, "SD mount already running");
        return ESP_ERR_INVALID_STATE;
    }
    mount_log.used = 0;
    mount_log.escape = 0;
    mount_log.first_error[0] = '\0';
    mount_log.owner = xTaskGetCurrentTaskHandle();
    mount_log.previous = esp_log_set_vprintf(mount_vprintf);
    portEXIT_CRITICAL(&mount_log_lock);

    esp_err_t err = esp_board_manager_init_device_by_name("fs_sdcard");

    portENTER_CRITICAL(&mount_log_lock);
    esp_log_set_vprintf(mount_log.previous);
    portEXIT_CRITICAL(&mount_log_lock);
    if (err != ESP_OK) {
        capture_char('\n');
        snprintf(detail, size, "mount: %s (0x%x)%s%s", esp_err_to_name(err),
                 (unsigned)err, mount_log.first_error[0] ? "; " : "",
                 mount_log.first_error);
    }
    portENTER_CRITICAL(&mount_log_lock);
    mount_log.owner = NULL;
    portEXIT_CRITICAL(&mount_log_lock);
    return err;
}

static bool sd_cancelled(const atomic_bool *cancel, char *detail, size_t size)
{
    if (cancel && atomic_load(cancel)) {
        snprintf(detail, size, "SD scan cancelled");
        return true;
    }
    return false;
}
#endif

esp_err_t test_storage_mount_audio(void)
{
    if (esp_spiffs_mounted("audio")) return ESP_OK;
    const esp_vfs_spiffs_conf_t cfg = {.base_path="/audio", .partition_label="audio", .max_files=2, .format_if_mount_failed=false};
    return esp_vfs_spiffs_register(&cfg);
}
esp_err_t test_storage_sd(char names[TEST_DIRECTORY_LIMIT][TEST_NAME_SIZE], size_t *count,
                          const atomic_bool *cancel, char *detail, size_t size)
{
    *count = 0;
    memset(names, 0, TEST_DIRECTORY_LIMIT * TEST_NAME_SIZE);
#if CONFIG_ESP_BOARD_DEV_FS_FAT_SUPPORT
    if (sd_cancelled(cancel, detail, size)) return ESP_ERR_INVALID_STATE;
    dev_fs_fat_handle_t *handle = NULL;
    esp_board_manager_get_device_handle("fs_sdcard", (void **)&handle);
    if (!handle || !handle->card || !handle->mount_point) {
        esp_err_t err = mount_sd(detail, size);
        if (err != ESP_OK) {
            return err;
        }
        esp_board_manager_get_device_handle("fs_sdcard",(void **)&handle);
    }
    if (!handle || !handle->card || !handle->mount_point) {
        snprintf(detail,size,"mount: device handle unavailable");
        return ESP_ERR_INVALID_STATE;
    }
    if (sd_cancelled(cancel, detail, size)) return ESP_ERR_INVALID_STATE;
    DIR *dir = opendir(handle->mount_point);
    if (!dir) {
        int saved = errno;
        snprintf(detail,size,"opendir: %s (errno=%d)",strerror(saved),saved);
        return ESP_FAIL;
    }
    esp_err_t result = ESP_OK;
    for (;;) {
        if (sd_cancelled(cancel, detail, size)) {
            result = ESP_ERR_INVALID_STATE;
            break;
        }
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (sd_cancelled(cancel, detail, size)) {
            result = ESP_ERR_INVALID_STATE;
            break;
        }
        if (!entry) {
            if (errno) {
                int saved=errno;
                snprintf(detail,size,"readdir: %s (errno=%d)",strerror(saved),saved);
                result=ESP_FAIL;
            }
            break;
        }
        if (!strcmp(entry->d_name,".") || !strcmp(entry->d_name,"..")) continue;
        char path[384];
        int n = snprintf(path,sizeof(path),"%s/%s",handle->mount_point,entry->d_name);
        if (n < 0 || (size_t)n >= sizeof(path)) { snprintf(detail,size,"directory path too long"); result=ESP_ERR_INVALID_SIZE; break; }
        if (sd_cancelled(cancel, detail, size)) {
            result = ESP_ERR_INVALID_STATE;
            break;
        }
        struct stat st;
        if (stat(path,&st)) {
            int saved=errno;
            snprintf(detail,size,"stat: %s (errno=%d)",strerror(saved),saved);
            result=ESP_FAIL; break;
        }
        if (sd_cancelled(cancel, detail, size)) {
            result = ESP_ERR_INVALID_STATE;
            break;
        }
        if (S_ISDIR(st.st_mode)) {
            ESP_LOGI("sd_test","directory: %s",entry->d_name);
            test_directory_insert(names,count,entry->d_name);
        }
    }
    if (closedir(dir) != 0 && result == ESP_OK) {
        int saved = errno;
        snprintf(detail, size, "closedir: %s (errno=%d)", strerror(saved), saved);
        result = ESP_FAIL;
    }
    if (result == ESP_OK) snprintf(detail,size,"%s: %u directories shown",handle->mount_point,(unsigned)*count);
    return result;
#else
    (void)cancel;
    snprintf(detail, size, "SD card support is not enabled");
    return ESP_ERR_NOT_SUPPORTED;
#endif
}
