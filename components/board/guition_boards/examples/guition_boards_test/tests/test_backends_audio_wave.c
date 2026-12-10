#include <assert.h>
#include "../main/test_audio.c"
static size_t written;
int dac_continuous_write(void *h, const void *data, size_t n, size_t *out, int ms)
{
    (void)h;
    assert(ms == 100);
#if CONFIG_DAC_DMA_AUTO_16BIT_ALIGN
    const uint8_t *p = data;
    assert(n == 9);
    assert(p[0] == 112 && p[3] == 128 && p[6] == 143);
#else
    const uint16_t *p = data;
    assert(n == 18);
    assert(p[0] == 112U << 8 && p[3] == 128U << 8 && p[6] == 143U << 8);
#endif
    *out = n;
    written = n;
    return ESP_OK;
}
static void put32(uint8_t *p, uint32_t v)
{
    for (unsigned i = 0; i < 4; i++)
        p[i] = v >> (i * 8);
}
int main(void)
{
    uint8_t h[44] = {0};
    memcpy(h, "RIFF", 4);
    put32(h + 4, 160036);
    memcpy(h + 8, "WAVEfmt ", 8);
    put32(h + 16, 16);
    h[20] = 1;
    h[22] = 1;
    put32(h + 24, 16000);
    put32(h + 28, 32000);
    h[32] = 2;
    h[34] = 16;
    memcpy(h + 36, "data", 4);
    put32(h + 40, 160000);
    FILE *f = tmpfile();
    assert(f);
    assert(fwrite(h, 1, 44, f) == 44);
    assert(fseek(f, 160043, SEEK_SET) == 0);
    fputc(0, f);
    assert(locate_wave(f) == ESP_OK);
    assert(ftell(f) == 44);
    fseek(f, 24, SEEK_SET);
    fputc(0, f);
    assert(locate_wave(f) == ESP_ERR_INVALID_ARG);
    fclose(f);
    f = tmpfile();
    assert(f);
    fwrite(h, 1, 44, f);
    assert(locate_wave(f) == ESP_ERR_INVALID_SIZE);
    fclose(f);
    int16_t samples[3] = {-32768, 0, 32767};
    periph_dac_handle_t dac = {0};
    audio_output_t output = {.native_dac = true, .repeat = 3, .dac = &dac};
    assert(output_write(&output, samples, 3) == ESP_OK && written > 0);
    puts("WAV validation, DAC 3x rate conversion and attenuation: PASS");
}
