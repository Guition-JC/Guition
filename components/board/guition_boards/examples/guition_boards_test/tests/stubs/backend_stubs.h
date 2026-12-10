/* Minimal host declarations for the driver boundary; firmware uses ESP-IDF headers. */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_STATE 1
#define ESP_ERR_INVALID_ARG 2
#define ESP_ERR_INVALID_SIZE 3
#define ESP_ERR_NOT_FOUND 4
#define ESP_ERR_NOT_SUPPORTED 5
#define ESP_ERR_NO_MEM 6
const char *esp_err_to_name(int);
bool esp_board_manager_check_name(const char *);
int esp_board_manager_init_device_by_name(const char *);
int esp_board_manager_deinit_device_by_name(const char *);
int esp_board_manager_get_device_handle(const char *, void **);
int esp_board_manager_get_device_config(const char *, void **);
int esp_board_manager_get_periph_handle(const char *, void **);
int esp_board_manager_get_periph_config(const char *, void **);
int esp_board_periph_init(const char *);
int esp_board_periph_deinit(const char *);
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
void *heap_caps_malloc(size_t, unsigned);
#define pdMS_TO_TICKS(x) (x)
void vTaskDelay(unsigned);
#define ESP_CODEC_DEV_OK 0
typedef struct {
    void *codec_dev;
} dev_audio_codec_handles_t;
typedef struct {
    const char *chip;
    struct { bool no_mclk; } codec_sys_cfg;
} dev_audio_codec_config_t;
typedef struct {
    unsigned sample_rate;
    unsigned channel;
    unsigned bits_per_sample;
    unsigned channel_mask;
    int mclk_multiple;
} esp_codec_dev_sample_info_t;
int esp_codec_dev_open(void *, esp_codec_dev_sample_info_t *);
int esp_codec_dev_close(void *);
int esp_codec_dev_set_in_gain(void *, float);
int esp_codec_dev_set_out_vol(void *, int);
int esp_codec_dev_read(void *, void *, int);
int esp_codec_dev_write(void *, void *, int);
typedef struct {
    void *continuous;
} periph_dac_handle_t;
typedef struct {
    int role;
    struct {
        unsigned freq_hz;
    } continuous_cfg;
} periph_dac_config_t;
#define ESP_BOARD_PERIPH_ROLE_CONTINUOUS 1
int dac_continuous_enable(void *);
int dac_continuous_disable(void *);
int dac_continuous_write(void *, const void *, size_t, size_t *, int);

#define ESP_CODEC_DEV_NOT_SUPPORT -8

#include <stdarg.h>
typedef struct {
    void *card;
    char *mount_point;
} dev_fs_fat_handle_t;
typedef struct {
    const char *base_path;
    const char *partition_label;
    int max_files;
    bool format_if_mount_failed;
} esp_vfs_spiffs_conf_t;
bool esp_spiffs_mounted(const char *);
int esp_vfs_spiffs_register(const esp_vfs_spiffs_conf_t *);
typedef int (*vprintf_like_t)(const char *, va_list);
vprintf_like_t esp_log_set_vprintf(vprintf_like_t);
#define ESP_LOGI(...) ((void)0)
typedef void *TaskHandle_t;
TaskHandle_t xTaskGetCurrentTaskHandle(void);
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(x) ((void)(x))
#define portEXIT_CRITICAL(x) ((void)(x))
