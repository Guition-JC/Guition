#include "../main/test_audio.c"
#include <assert.h>
static int refs, opens, volume;
static unsigned expected_channels = 1, expected_rate = 16000;
static size_t written_samples;
static bool check_es8389_pcm;
static const int16_t source_pattern[] = {-32768, -1234, 0, 4321, 32767};
static dev_audio_codec_handles_t output_handle = {.codec_dev = (void *)1};
static dev_audio_codec_config_t output_config = {.chip = "internal"};
bool esp_board_manager_check_name(const char *name) { return !strcmp(name, "audio_dac"); }
int esp_board_manager_init_device_by_name(const char *name)
{
    assert(!strcmp(name, "audio_dac"));
    ++refs;
    return ESP_OK;
}
int esp_board_manager_deinit_device_by_name(const char *name)
{
    assert(!strcmp(name, "audio_dac"));
    --refs;
    return ESP_OK;
}
int esp_board_manager_get_device_handle(const char *name, void **handle)
{
    (void)name;
    *handle = &output_handle;
    return ESP_OK;
}
int esp_board_manager_get_device_config(const char *name, void **config)
{
    (void)name;
    *config = &output_config;
    return ESP_OK;
}
int esp_codec_dev_open(void *handle, esp_codec_dev_sample_info_t *format)
{
    (void)handle;
    assert(format->sample_rate == expected_rate && format->channel == expected_channels);
    if (expected_channels == 2) {
        assert(format->channel_mask == 3 && format->bits_per_sample == 16);
    }
    ++opens;
    return ESP_CODEC_DEV_OK;
}
int esp_codec_dev_close(void *handle)
{
    (void)handle;
    --opens;
    return ESP_CODEC_DEV_OK;
}
int esp_codec_dev_set_out_vol(void *handle, int value)
{
    (void)handle;
    volume = value;
    return ESP_CODEC_DEV_OK;
}
int esp_codec_dev_write(void *handle, void *data, int bytes)
{
    (void)handle;
    const int16_t *pcm = data;
    assert(bytes > 0 && bytes % 2 == 0);
    size_t first_frame = written_samples / 6;
    written_samples += bytes / 2;
    if (check_es8389_pcm) {
        assert(bytes % 12 == 0);
        for (int i = 0; i < bytes / 2; i += 6) {
            for (int j = 0; j < 6; ++j) {
                assert(pcm[i + j] == source_pattern[(first_frame + i / 6) % 5]);
            }
        }
    }
    return ESP_CODEC_DEV_OK;
}
int main(void)
{
    audio_output_t out = {0};
    assert(output_open(&out) == ESP_OK);
    printf("internal codec volume: %d (expected 60)\n", volume);
    fflush(stdout);
    assert(volume == 60);
    assert(output_close(&out) == ESP_OK && refs == 0 && opens == 0);
    output_config.chip = "es8311";
    memset(&out, 0, sizeof(out));
    assert(output_open(&out) == ESP_OK);
    assert(volume == 30);
    assert(output_close(&out) == ESP_OK && refs == 0 && opens == 0);
    output_config.chip = "es8389";
    output_config.codec_sys_cfg.no_mclk = true;
    expected_channels = 2;
    expected_rate = 48000;
    memset(&out, 0, sizeof(out));
    assert(output_open(&out) == ESP_OK);
    assert(volume == 60);
    check_es8389_pcm = true;
    for (size_t pos = 0; pos < AUDIO_SAMPLES;) {
        int16_t samples[CHUNK_SAMPLES];
        size_t count = AUDIO_SAMPLES - pos;
        if (count > CHUNK_SAMPLES) count = CHUNK_SAMPLES;
        for (size_t i = 0; i < count; ++i) samples[i] = source_pattern[(pos + i) % 5];
        assert(output_write(&out, samples, count) == ESP_OK);
        for (size_t i = 0; i < count; ++i) assert(samples[i] == source_pattern[(pos + i) % 5]);
        pos += count;
    }
    assert(written_samples == 48000 * 2 * 5);
    assert(output_close(&out) == ESP_OK && refs == 0 && opens == 0);
    output_config.codec_sys_cfg.no_mclk = false;
    expected_channels = 1;
    expected_rate = 16000;
    memset(&out, 0, sizeof(out));
    assert(output_open(&out) == ESP_OK);
    assert(output_close(&out) == ESP_OK && refs == 0 && opens == 0);
    puts("Codec volume isolation, ES8389 48 kHz stereo PCM and five-second duration: PASS");
}
