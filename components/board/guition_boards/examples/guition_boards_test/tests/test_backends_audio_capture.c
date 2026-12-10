#include <assert.h>
#include "../main/test_audio.c"
static int refs, opens, reads, samples_read, gain_result = ESP_CODEC_DEV_NOT_SUPPORT;
static dev_audio_codec_handles_t input = {.codec_dev = (void *)1};
static dev_audio_codec_config_t input_config = {.chip = "es8311"};
static bool read_failure;
static atomic_bool *cancel_on_read;
int esp_board_manager_init_device_by_name(const char *name)
{
    assert(!strcmp(name, "audio_adc"));
    ++refs;
    return ESP_OK;
}
int esp_board_manager_deinit_device_by_name(const char *name)
{
    (void)name;
    --refs;
    return ESP_OK;
}
int esp_board_manager_get_device_handle(const char *name, void **out)
{
    (void)name;
    *out = &input;
    return ESP_OK;
}
int esp_board_manager_get_device_config(const char *name, void **out)
{
    assert(!strcmp(name, "audio_adc"));
    *out = &input_config;
    return ESP_OK;
}
int esp_codec_dev_open(void *h, esp_codec_dev_sample_info_t *f)
{
    (void)h;
    assert(f->sample_rate == 16000 && f->channel_mask == 1);
    assert(f->channel == (input_config.codec_sys_cfg.no_mclk ? 4 : 1));
    ++opens;
    return 0;
}
int esp_codec_dev_close(void *h)
{
    (void)h;
    --opens;
    return 0;
}
int esp_codec_dev_set_in_gain(void *h, float gain)
{
    (void)h;
    assert(gain == 0);
    return gain_result;
}
int esp_codec_dev_read(void *h, void *data, int bytes)
{
    (void)h;
    if (read_failure) {
        return -99;
    }
    memset(data, 0, bytes);
    samples_read += bytes / 2;
    ++reads;
    if (cancel_on_read) {
        atomic_store(cancel_on_read, true);
    }
    return 0;
}
int main(void)
{
    int16_t *data = malloc(AUDIO_SAMPLES * 2);
    assert(data);
    atomic_bool cancel = ATOMIC_VAR_INIT(false);
    assert(capture(data, &cancel) == ESP_OK);
    assert(samples_read == 80000 && reads > 0 && refs == 0 && opens == 0);
    input_config.chip = "es8389";
    input_config.codec_sys_cfg.no_mclk = true;
    samples_read = 0;
    assert(capture(data, &cancel) == ESP_OK);
    assert(samples_read == 80000 && refs == 0 && opens == 0);
    atomic_store(&cancel, true);
    reads = 0;
    assert(capture(data, &cancel) == ESP_ERR_INVALID_STATE);
    assert(reads == 0 && refs == 0 && opens == 0);
    atomic_store(&cancel, false);
    gain_result = -99;
    assert(capture(data, &cancel) == ESP_FAIL);
    assert(reads == 0 && refs == 0 && opens == 0);
    gain_result = ESP_CODEC_DEV_OK;
    read_failure = true;
    assert(capture(data, &cancel) == ESP_FAIL);
    assert(refs == 0 && opens == 0);
    read_failure = false;
    cancel_on_read = &cancel;
    samples_read = 0;
    assert(capture(data, &cancel) == ESP_ERR_INVALID_STATE);
    assert(samples_read > 0 && samples_read < 80000 && refs == 0 && opens == 0);
    free(data);
    puts("Fixed-gain capture, 5-second sample count, cancellation, I/O/gain failure and reference "
         "cleanup: PASS");
}
