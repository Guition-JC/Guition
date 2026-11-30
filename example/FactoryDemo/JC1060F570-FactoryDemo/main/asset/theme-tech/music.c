#include "sdkconfig.h"
#include "theme_images.h"

#if CONFIG_ESP_BOARD_JC8048F550 || CONFIG_ESP_BOARD_JC8048F543
#define ALBUM_SIZE 158
#define DISC_SIZE 256
#define TONEARM_WIDTH 128
#else
#define ALBUM_SIZE 188
#define DISC_SIZE 304
#define TONEARM_WIDTH 143
#endif

#define DISC_OFFSET THEME_IMAGE_BYTES(ALBUM_SIZE, ALBUM_SIZE)
#define TONEARM_OFFSET (DISC_OFFSET + THEME_IMAGE_BYTES(DISC_SIZE, DISC_SIZE))

extern const uint8_t _binary_tech_music_artwork_bin_start[];

THEME_IMAGE(tech_img_album, ALBUM_SIZE, ALBUM_SIZE, _binary_tech_music_artwork_bin_start);
THEME_IMAGE(tech_img_disc, DISC_SIZE, DISC_SIZE, _binary_tech_music_artwork_bin_start + DISC_OFFSET);
THEME_IMAGE(tech_img_tonearm, TONEARM_WIDTH, DISC_SIZE,
            _binary_tech_music_artwork_bin_start + TONEARM_OFFSET);
