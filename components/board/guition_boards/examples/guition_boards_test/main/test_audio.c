#include "test_audio.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdkconfig.h"
#include "esp_board_manager.h"
#include "esp_board_periph.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#if CONFIG_ESP_BOARD_DEV_AUDIO_CODEC_SUPPORT
#include "dev_audio_codec.h"
#endif
#if CONFIG_ESP_BOARD_PERIPH_DAC_SUPPORT
#include "periph_dac.h"
#endif

#define AUDIO_RATE 16000U
#define AUDIO_SAMPLES (AUDIO_RATE * 5U)
#define CHUNK_SAMPLES 256U
#define DAC_MAX_REPEAT 6U

typedef struct {
#if CONFIG_ESP_BOARD_DEV_AUDIO_CODEC_SUPPORT
    dev_audio_codec_handles_t *codec;
    bool es8389_playback;
#endif
#if CONFIG_ESP_BOARD_PERIPH_DAC_SUPPORT
    periph_dac_handle_t *dac;
    unsigned repeat;
#endif
    bool native_dac;
    bool initialized;
    bool opened;
} audio_output_t;

static bool cancelled(const atomic_bool *cancel)
{
    return cancel && atomic_load(cancel);
}

bool test_audio_has_output(void)
{
#if CONFIG_ESP_BOARD_DEV_AUDIO_CODEC_SUPPORT
    if (esp_board_manager_check_name("audio_dac")) return true;
#endif
#if CONFIG_ESP_BOARD_PERIPH_DAC_SUPPORT
    if (esp_board_manager_check_name("dac_audio_out")) return true;
#endif
    return false;
}

bool test_audio_has_input(void)
{
#if CONFIG_ESP_BOARD_DEV_AUDIO_CODEC_SUPPORT
    return esp_board_manager_check_name("audio_adc");
#else
    return false;
#endif
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static unsigned le16(const uint8_t *p)
{
    return p[0] | ((unsigned)p[1] << 8);
}

/* Locate a complete five-second PCM payload without assuming a 44-byte header. */
static esp_err_t locate_wave(FILE *file)
{
    uint8_t header[16];
    if (fseek(file, 0, SEEK_END) != 0) {
        return ESP_FAIL;
    }
    long size = ftell(file);
    rewind(file);
    if (size < 12 || fread(header, 1, 12, file) != 12 ||
        memcmp(header, "RIFF", 4) || memcmp(header + 8, "WAVE", 4)) {
        return ESP_ERR_INVALID_ARG;
    }
    uint64_t end = (uint64_t)le32(header + 4) + 8;
    if (end > (uint64_t)size) {
        return ESP_ERR_INVALID_SIZE;
    }
    bool valid_format = false;
    while ((uint64_t)ftell(file) + 8 <= end) {
        if (fread(header, 1, 8, file) != 8) {
            return ESP_FAIL;
        }
        uint32_t length = le32(header + 4);
        long start = ftell(file);
        uint64_t next = (uint64_t)start + length + (length & 1U);
        if (next > end) {
            return ESP_ERR_INVALID_SIZE;
        }
        if (!memcmp(header, "fmt ", 4)) {
            if (length < 16 || fread(header, 1, 16, file) != 16) {
                return ESP_ERR_INVALID_ARG;
            }
            valid_format = le16(header) == 1 && le16(header + 2) == 1 &&
                           le32(header + 4) == AUDIO_RATE &&
                           le32(header + 8) == AUDIO_RATE * 2 &&
                           le16(header + 12) == 2 && le16(header + 14) == 16;
        } else if (!memcmp(header, "data", 4)) {
            return valid_format && length == AUDIO_SAMPLES * 2 ?
                   ESP_OK : ESP_ERR_INVALID_ARG;
        }
        if (fseek(file, (long)next, SEEK_SET) != 0) {
            return ESP_FAIL;
        }
    }
    return ESP_ERR_NOT_FOUND;
}

#if CONFIG_ESP_BOARD_DEV_AUDIO_CODEC_SUPPORT
static esp_err_t open_codec(dev_audio_codec_handles_t *handle,
                            const dev_audio_codec_config_t *config, bool playback)
{
    if (!handle || !handle->codec_dev || !config || !config->chip) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_codec_dev_sample_info_t format = {
        .sample_rate = AUDIO_RATE, .channel = 1, .bits_per_sample = 16,
        .channel_mask = 1, .mclk_multiple = 256,
    };
    if (!strcmp(config->chip, "es8389") && config->codec_sys_cfg.no_mclk) {
        if (playback) {
            /* Match general/music's ES8389 playback stream. */
            format.sample_rate = 48000;
            format.channel = 2;
            format.channel_mask = 3;
        } else {
            /* Four physical TDM slots, with one microphone selected. */
            format.channel = 4;
        }
    }
    return esp_codec_dev_open(handle->codec_dev, &format) == ESP_CODEC_DEV_OK ?
           ESP_OK : ESP_FAIL;
}

static esp_err_t capture(int16_t *samples, const atomic_bool *cancel)
{
    esp_err_t err = esp_board_manager_init_device_by_name("audio_adc");
    if (err != ESP_OK) {
        return err;
    }
    dev_audio_codec_handles_t *input = NULL;
    dev_audio_codec_config_t *config = NULL;
    bool opened = false;
    err = esp_board_manager_get_device_config("audio_adc", (void **)&config);
    if (err == ESP_OK) {
        err = esp_board_manager_get_device_handle("audio_adc", (void **)&input);
    }
    if (err == ESP_OK) {
        err = open_codec(input, config, false);
        opened = err == ESP_OK;
    }
    if (err == ESP_OK) {
        /* Digital microphones and internal ADC paths can have fixed gain. */
        int gain_err = esp_codec_dev_set_in_gain(input->codec_dev, 0);
        if (gain_err != ESP_CODEC_DEV_OK && gain_err != ESP_CODEC_DEV_NOT_SUPPORT) {
            err = ESP_FAIL;
        }
    }
    for (size_t pos = 0; err == ESP_OK && pos < AUDIO_SAMPLES;) {
        if (cancelled(cancel)) {
            err = ESP_ERR_INVALID_STATE;
            break;
        }
        size_t count = AUDIO_SAMPLES - pos;
        if (count > CHUNK_SAMPLES) {
            count = CHUNK_SAMPLES;
        }
        if (esp_codec_dev_read(input->codec_dev, samples + pos, count * sizeof(*samples)) != ESP_CODEC_DEV_OK) {
            err = ESP_FAIL;
            break;
        }
        pos += count;
    }
    if (opened && esp_codec_dev_close(input->codec_dev) != ESP_CODEC_DEV_OK && err == ESP_OK) {
        err = ESP_FAIL;
    }
    esp_err_t cleanup = esp_board_manager_deinit_device_by_name("audio_adc");
    return err == ESP_OK ? cleanup : err;
}
#endif

static esp_err_t output_open(audio_output_t *output)
{
    (void)output;
#if CONFIG_ESP_BOARD_DEV_AUDIO_CODEC_SUPPORT
    if (esp_board_manager_check_name("audio_dac")) {
        esp_err_t err = esp_board_manager_init_device_by_name("audio_dac");
        if (err != ESP_OK) {
            return err;
        }
        output->initialized = true;
        dev_audio_codec_config_t *config = NULL;
        err = esp_board_manager_get_device_config("audio_dac", (void **)&config);
        if (err != ESP_OK || !config || !config->chip) {
            return err == ESP_OK ? ESP_ERR_INVALID_STATE : err;
        }
        /* At 16 kHz, the software-volume fade in esp_codec_dev 2.0.0-beta5
         * rounds the step for volume 30 to zero and stays muted. Internal
         * I2S amplifiers use this path; 60 gives a nonzero step. Keep the
         * existing PCM attenuation for internal amplifiers. */
        output->es8389_playback = !strcmp(config->chip, "es8389") && config->codec_sys_cfg.no_mclk;
        int volume = !strcmp(config->chip, "internal") || output->es8389_playback ? 60 : 30;
        err = esp_board_manager_get_device_handle("audio_dac", (void **)&output->codec);
        if (err == ESP_OK) {
            err = open_codec(output->codec, config, true);
            output->opened = err == ESP_OK;
        }
        if (err == ESP_OK && esp_codec_dev_set_out_vol(output->codec->codec_dev, volume) != ESP_CODEC_DEV_OK) {
            err = ESP_FAIL;
        }
        return err;
    }
#endif
#if CONFIG_ESP_BOARD_PERIPH_DAC_SUPPORT
    if (esp_board_manager_check_name("dac_audio_out")) {
        periph_dac_config_t *config = NULL;
        esp_err_t err = esp_board_manager_get_periph_config("dac_audio_out", (void **)&config);
        if (err != ESP_OK) {
            return err;
        }
        if (!config || config->role != ESP_BOARD_PERIPH_ROLE_CONTINUOUS ||
            config->continuous_cfg.freq_hz % AUDIO_RATE ||
            config->continuous_cfg.freq_hz < AUDIO_RATE ||
            config->continuous_cfg.freq_hz / AUDIO_RATE > DAC_MAX_REPEAT) {
            return ESP_ERR_NOT_SUPPORTED;
        }
        output->native_dac = true;
        output->repeat = config->continuous_cfg.freq_hz / AUDIO_RATE;
        err = esp_board_periph_init("dac_audio_out");
        if (err != ESP_OK) {
            return err;
        }
        output->initialized = true;
        err = esp_board_manager_get_periph_handle("dac_audio_out", (void **)&output->dac);
        if (err == ESP_OK && output->dac) {
            err = dac_continuous_enable(output->dac->continuous);
            output->opened = err == ESP_OK;
        } else if (err == ESP_OK) {
            err = ESP_ERR_INVALID_STATE;
        }
        return err;
    }
#endif
    return ESP_ERR_NOT_SUPPORTED;
}

static esp_err_t output_write(audio_output_t *output, int16_t *samples, size_t count)
{
#if CONFIG_ESP_BOARD_PERIPH_DAC_SUPPORT
    if (output->native_dac) {
#if CONFIG_DAC_DMA_AUTO_16BIT_ALIGN
        uint8_t data[CHUNK_SAMPLES * DAC_MAX_REPEAT];
#else
        uint16_t data[CHUNK_SAMPLES * DAC_MAX_REPEAT];
#endif
        size_t length = 0;
        for (size_t i = 0; i < count; ++i) {
            /* Limit native DAC output to one eighth of full-scale PCM amplitude. */
            unsigned value = 128 + samples[i] / 2048;
            for (unsigned n = 0; n < output->repeat; ++n) {
#if CONFIG_DAC_DMA_AUTO_16BIT_ALIGN
                data[length++] = value;
#else
                data[length++] = value << 8;
#endif
            }
        }
        size_t loaded = 0;
        size_t bytes = length * sizeof(data[0]);
        esp_err_t err = dac_continuous_write(output->dac->continuous, data, bytes, &loaded, 100);
        return err == ESP_OK && loaded != bytes ? ESP_FAIL : err;
    }
#endif
#if CONFIG_ESP_BOARD_DEV_AUDIO_CODEC_SUPPORT
    if (output->codec) {
        if (count > CHUNK_SAMPLES) {
            return ESP_ERR_INVALID_SIZE;
        }
        if (output->es8389_playback) {
            int16_t stereo[CHUNK_SAMPLES * 3 * 2];
            for (size_t i = 0; i < count; ++i) {
                /* 16 -> 48 kHz sample hold, duplicated to left and right.
                 * Keep the source amplitude, as in general/music. */
                for (unsigned j = 0; j < 6; ++j) stereo[i * 6 + j] = samples[i];
            }
            return esp_codec_dev_write(output->codec->codec_dev, stereo, count * 6 * sizeof(*stereo)) == ESP_CODEC_DEV_OK ?
                   ESP_OK : ESP_FAIL;
        }
        for (size_t i = 0; i < count; ++i) {
            samples[i] /= 4;
        }
        return esp_codec_dev_write(output->codec->codec_dev, samples, count * sizeof(*samples)) == ESP_CODEC_DEV_OK ?
               ESP_OK : ESP_FAIL;
    }
#endif
    (void)output;
    (void)samples;
    (void)count;
    return ESP_ERR_NOT_SUPPORTED;
}

static esp_err_t output_close(audio_output_t *output)
{
    esp_err_t err = ESP_OK;
    esp_err_t cleanup = ESP_OK;
#if CONFIG_ESP_BOARD_PERIPH_DAC_SUPPORT
    if (output->native_dac) {
        if (output->opened) {
            err = dac_continuous_disable(output->dac->continuous);
        }
        if (output->initialized) {
            cleanup = esp_board_periph_deinit("dac_audio_out");
        }
        return err == ESP_OK ? cleanup : err;
    }
#endif
#if CONFIG_ESP_BOARD_DEV_AUDIO_CODEC_SUPPORT
    if (output->opened && esp_codec_dev_close(output->codec->codec_dev) != ESP_CODEC_DEV_OK) {
        err = ESP_FAIL;
    }
    if (output->initialized) {
        cleanup = esp_board_manager_deinit_device_by_name("audio_dac");
    }
#endif
    (void)output;
    return err == ESP_OK ? cleanup : err;
}

esp_err_t test_audio_run(bool record, const atomic_bool *cancel, char *detail, size_t detail_size)
{
    audio_output_t output = {0};
    int16_t *recording = NULL;
    FILE *file = NULL;
    esp_err_t err = ESP_OK;
    const char *stage = "Audio output unavailable";
    if (!test_audio_has_output()) {
        err = ESP_ERR_NOT_SUPPORTED;
        goto cleanup;
    }
    if (cancelled(cancel)) {
        err = ESP_ERR_INVALID_STATE;
        goto cleanup;
    }
    if (record) {
        stage = "Microphone unavailable";
        if (!test_audio_has_input()) {
            err = ESP_ERR_NOT_SUPPORTED;
            goto cleanup;
        }
        stage = "Recording requires 160000 contiguous bytes of PSRAM";
        recording = heap_caps_malloc(AUDIO_SAMPLES * sizeof(*recording), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!recording) {
            err = ESP_ERR_NO_MEM;
            goto cleanup;
        }
        stage = "Record 5 seconds at 16 kHz mono PCM16";
#if CONFIG_ESP_BOARD_DEV_AUDIO_CODEC_SUPPORT
        err = capture(recording, cancel);
#else
        err = ESP_ERR_NOT_SUPPORTED;
#endif
        if (err != ESP_OK) {
            goto cleanup;
        }
    } else {
        stage = "Open /audio/tone.wav";
        file = fopen("/audio/tone.wav", "rb");
        if (!file) {
            err = ESP_ERR_NOT_FOUND;
            goto cleanup;
        }
        stage = "WAV must contain 5 seconds of 16 kHz mono PCM16";
        err = locate_wave(file);
        if (err != ESP_OK) {
            goto cleanup;
        }
    }
    if (cancelled(cancel)) {
        err = ESP_ERR_INVALID_STATE;
        goto cleanup;
    }
    stage = "Initialize audio output";
    err = output_open(&output);
    if (err != ESP_OK) {
        goto cleanup;
    }
    stage = record ? "Play completed recording" : "Play /audio/tone.wav";
    for (size_t pos = 0; pos < AUDIO_SAMPLES;) {
        int16_t chunk[CHUNK_SAMPLES];
        if (cancelled(cancel)) {
            err = ESP_ERR_INVALID_STATE;
            goto cleanup;
        }
        size_t count = AUDIO_SAMPLES - pos;
        if (count > CHUNK_SAMPLES) {
            count = CHUNK_SAMPLES;
        }
        if (recording) {
            memcpy(chunk, recording + pos, count * sizeof(*chunk));
        } else if (fread(chunk, sizeof(*chunk), count, file) != count) {
            err = ESP_FAIL;
            goto cleanup;
        }
        err = output_write(&output, chunk, count);
        if (err != ESP_OK) {
            goto cleanup;
        }
        pos += count;
    }
    {
        int16_t silence[CHUNK_SAMPLES] = {0};
        err = output_write(&output, silence, CHUNK_SAMPLES);
        if (err != ESP_OK) {
            goto cleanup;
        }
    }
    /* Allow queued DMA samples to finish, with cancellation still observed. */
    for (unsigned i = 0; i < 30; ++i) {
        if (cancelled(cancel)) {
            err = ESP_ERR_INVALID_STATE;
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }

cleanup:;
    esp_err_t close_err = output_close(&output);
    if (err == ESP_OK && close_err != ESP_OK) {
        stage = "Release audio output";
        err = close_err;
    }
    if (file) {
        fclose(file);
    }
    free(recording);
    bool was_cancelled = cancelled(cancel);
    if (was_cancelled) {
        err = ESP_ERR_INVALID_STATE;
    }
    if (detail && detail_size) {
        if (was_cancelled) {
            snprintf(detail, detail_size, "Audio cancelled; playback stopped");
        } else if (err == ESP_OK) {
            snprintf(detail, detail_size, "%s; confirm sound by listening",
                     record ? "5-second recording and playback completed" : "5-second test tone completed");
        } else {
            snprintf(detail, detail_size, "%s: %s", stage, esp_err_to_name(err));
        }
    }
    return err;
}
