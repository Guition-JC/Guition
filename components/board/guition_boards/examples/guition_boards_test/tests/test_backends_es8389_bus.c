#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "codec_dev_i2s_bus.h"
#include "codec_dev_layout.h"
#include "codec_dev_map.h"
#include "codec_dev_priv.h"
#include CODEC_ES8389_SOURCE

static uint8_t registers[256];
static const esp_codec_dev_map_query_t *registered_query;
static codec_dev_i2s_candidate_t candidate;
static esp_codec_dev_type_t test_direction;

static int read_reg(const audio_codec_ctrl_if_t *h, int reg, int reglen, void *data, int length)
{
    (void)h;
    (void)reglen;
    assert(length == 1);
    *(uint8_t *)data = registers[reg];
    return ESP_CODEC_DEV_OK;
}

static int write_reg(const audio_codec_ctrl_if_t *h, int reg, int reglen, void *data, int length)
{
    (void)h;
    (void)reglen;
    assert(length == 1);
    registers[reg] = *(uint8_t *)data;
    return ESP_CODEC_DEV_OK;
}

static int set_query(const audio_codec_data_if_t *h, esp_codec_dev_type_t direction,
                     const esp_codec_dev_map_query_t *query)
{
    (void)h;
    assert(direction == test_direction);
    registered_query = query;
    return ESP_CODEC_DEV_OK;
}

static int get_mode(const audio_codec_data_if_t *h, esp_codec_dev_i2s_mode_t *input,
                    esp_codec_dev_i2s_mode_t *output)
{
    (void)h;
    *input = *output = ESP_CODEC_DEV_I2S_MODE_TDM_PHILIPS;
    return ESP_CODEC_DEV_OK;
}

static int get_bus(const audio_codec_data_if_t *h, esp_codec_dev_type_t direction,
                   esp_codec_dev_bus_info_t *bus)
{
    (void)h;
    assert(direction == test_direction);
    *bus = candidate.bus;
    return ESP_CODEC_DEV_OK;
}

int main(int argc, char **argv)
{
    if (argc < 2 || argc > 3 || (strcmp(argv[1], "1") && strcmp(argv[1], "4")) ||
        (argc == 3 && strcmp(argv[2], "input"))) {
        fprintf(stderr, "usage: %s 1|4 [input]\n", argv[0]);
        return 2;
    }
    test_direction = argc == 3 ? ESP_CODEC_DEV_TYPE_IN : ESP_CODEC_DEV_TYPE_OUT;
    const audio_codec_ctrl_if_t ctrl = {.read_reg = read_reg, .write_reg = write_reg};
    audio_codec_es8389_t hardware = {
        .base = {.ctrl_if = &ctrl, .hw_base.get_order_list = es8389_get_order_list},
        .is_open = true,
        .use_mclk = false,
    };
    const audio_codec_data_if_t data = {
        .set_map_query = set_query,
        .get_mode = get_mode,
        .get_bus_info = get_bus,
    };
    codec_dev_t device = {
        .codec_if = &hardware.base,
        .data_if = &data,
        .dev_caps = test_direction,
        .output_opened = test_direction == ESP_CODEC_DEV_TYPE_OUT,
        .input_opened = test_direction == ESP_CODEC_DEV_TYPE_IN,
        .order_row_count = CODEC_DEV_ORDER_TABLE_UNLOADED,
    };
    esp_codec_dev_sample_info_t format = {
        .sample_rate = 16000,
        .bits_per_sample = 16,
        .channel = atoi(argv[1]),
        .channel_mask = 1,
        .mclk_multiple = 256,
    };
    codec_dev_layout_plan_t plan;
    assert(codec_dev_layout_prepare_open(&device, &format, &plan) == ESP_CODEC_DEV_OK);
    assert(registered_query);
    const esp_codec_dev_channel_map_t *expected_map =
        test_direction == ESP_CODEC_DEV_TYPE_OUT ? &plan.expected_out_map : &plan.expected_in_map;
    assert(codec_dev_map_count(expected_map) == 1 && expected_map->value == 1);

    codec_dev_i2s_request_t request = {
        .mode = ESP_CODEC_DEV_I2S_MODE_TDM_PHILIPS,
        .dev_type = test_direction,
        .sample_info = format,
        .map_query = registered_query,
    };
    /* I2S data-interface contract normalizes mono to a two-slot planner frame. */
    if (request.sample_info.channel == 1)
        request.sample_info.channel = 2;
    assert(codec_dev_i2s_resolve(&request, &candidate) == ESP_CODEC_DEV_OK);
    assert(candidate.bus.slot_mask == 1 && candidate.bus.data_bit == 16);
    esp_codec_dev_channel_map_t dma_map;
    esp_codec_dev_bus_info_t bus;
    assert(codec_dev_layout_resolve_map_from_bus(&device, test_direction, &dma_map, &bus) ==
           ESP_CODEC_DEV_OK);
    assert(codec_dev_map_count(&dma_map) == 1 && dma_map.value == 1);

    registers[0xF0] = 0x1A;
    registers[0x23] = 0x80;
    assert(es8389_set_fs(&hardware.base.hw_base, &format, test_direction) == ESP_CODEC_DEV_OK);
    int selected = -1;
    for (size_t i = 0; i < sizeof(coeff_div) / sizeof(coeff_div[0]); ++i) {
        if (coeff_div[i].LRCK == format.sample_rate && coeff_div[i].Reg0x05 == registers[0x05] &&
            coeff_div[i].Reg0x06 == registers[0x06]) {
            /* At 16 kHz these clock registers also match a 72fs row; the
             * driver's actual selection is identified by serial-port divider registers. */
            if (coeff_div[i].Reg0x21 == registers[0x21] &&
                coeff_div[i].Reg0x22 == registers[0x22]) {
                assert(selected == -1);
                selected = i;
            }
        }
    }
    assert(selected >= 0);
    unsigned actual_bclk = bus.sample_rate * bus.total_frame_bits;
    unsigned selected_clock = coeff_div[selected].MCLK;
    assert((registers[0xF0] & 8) && (registers[0x23] & 0x80));
    bool passed = actual_bclk == selected_clock;
    printf("direction=%s app_channels=%u mask=1 layout=accepted pcm_channels=1 dma_slot=0 "
           "bus_slots=%u frame_bits=%u BCLK=%u selected_clock=%u: %s\n",
           test_direction == ESP_CODEC_DEV_TYPE_IN ? "input" : "output", format.channel,
           bus.total_slot, bus.total_frame_bits, actual_bclk, selected_clock,
           passed ? "PASS" : "FAIL");
    return passed ? 0 : 1;
}
