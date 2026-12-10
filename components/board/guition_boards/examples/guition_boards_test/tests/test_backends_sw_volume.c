#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "audio_codec_sw_vol.h"

/* Exercise the component implementation and its real interface declarations. */
int main(int argc, char **argv)
{
    if (argc < 2 || (strcmp(argv[1], "30") && strcmp(argv[1], "60"))) {
        fprintf(stderr, "usage: %s 30|60 [silent]\n", argv[0]);
        return 2;
    }
    int volume = atoi(argv[1]);
    bool expect_silent = argc > 2 && !strcmp(argv[2], "silent");
    /* Default esp_codec_dev curve: 0..100 maps -50..0 dB; volume 0 mutes. */
    float db = volume == 30 ? -35.0f : -20.0f;
    const audio_codec_vol_if_t *vol = audio_codec_new_sw_vol();
    assert(vol);
    esp_codec_dev_sample_info_t format = {
        .sample_rate = 16000, .channel = 1, .bits_per_sample = 16,
    };
    assert(vol->open(vol, &format, 50) == ESP_CODEC_DEV_OK);
    assert(vol->set_vol(vol, -96.0f) == ESP_CODEC_DEV_OK);
    assert(vol->set_vol(vol, db) == ESP_CODEC_DEV_OK);

    size_t nonzero = 0;
    size_t processed = 0;
    int peak = 0;
    while (processed < 80000) {
        int16_t pcm[256];
        size_t count = 80000 - processed;
        if (count > 256) count = 256;
        for (size_t i = 0; i < count; ++i) {
            pcm[i] = i % 2 ? 1534 : -1534;
        }
        assert(vol->process(vol, (uint8_t *)pcm, count * sizeof(*pcm),
                            (uint8_t *)pcm, count * sizeof(*pcm)) == ESP_CODEC_DEV_OK);
        for (size_t i = 0; i < count; ++i) {
            nonzero += pcm[i] != 0;
            int amplitude = abs(pcm[i]);
            if (amplitude > peak) peak = amplitude;
        }
        processed += count;
    }
    assert(vol->close(vol) == ESP_CODEC_DEV_OK);
    free((void *)vol);
    bool passed = expect_silent ? nonzero == 0 : nonzero > 0;
    printf("volume=%d db=%.0f frames=%zu nonzero=%zu peak=%d expected=%s: %s\n",
           volume, db, processed, nonzero, peak,
           expect_silent ? "silent" : "nonzero", passed ? "PASS" : "FAIL");
    return passed ? 0 : 1;
}
