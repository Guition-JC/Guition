#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  I2CTOOLS_INPUT_DECIMAL,
  I2CTOOLS_INPUT_HEX,
  I2CTOOLS_INPUT_HEX_BYTES,
} i2ctools_input_mode_t;

/** @brief Page-owned editor, keyboard and field bindings. */
typedef struct {
  lv_obj_t *overlay;
  lv_obj_t *keyboard;
  lv_obj_t *title;
  lv_obj_t *editor;
  lv_obj_t *active_field;
  struct {
    lv_obj_t *field;
    const char *title;
    i2ctools_input_mode_t mode;
  } fields[9];
  size_t field_count;
} i2ctools_view_input_t;

/**
 * @brief Create the shared editor and keyboard above the app's cards.
 * @param input Input state to initialize.
 * @param frame Fullscreen app frame.
 * @param font Font used for the field title.
 */
void i2ctools_view_input_init(i2ctools_view_input_t *input,
                              lv_obj_t *frame, const lv_font_t *font);
/**
 * @brief Bind a field to the shared editor.
 * @param input Input state.
 * @param field Field to bind.
 * @param title Field label with the same lifetime as the page.
 * @param mode Keyboard layout and editor mode for this field.
 */
void i2ctools_view_input_bind(i2ctools_view_input_t *input, lv_obj_t *field,
                              const char *title, i2ctools_input_mode_t mode);
/**
 * @brief Delete page keyboards and clear input bindings.
 * @param input Input state whose keyboards and bindings are cleared.
 */
void i2ctools_view_input_cleanup(i2ctools_view_input_t *input);
/**
 * @brief Parse a decimal field within inclusive bounds.
 * @param field Text field to parse.
 * @param minimum Smallest accepted value.
 * @param maximum Largest accepted value.
 * @param[out] value Receives the parsed value on success.
 * @return true when the complete field is valid and value has been written.
 */
bool i2ctools_view_input_read_decimal(const lv_obj_t *field, int32_t minimum,
                                      int32_t maximum, int32_t *value);
/**
 * @brief Parse a two-digit hexadecimal field with optional 0x prefix and surrounding whitespace.
 * @param field Text field to parse.
 * @param minimum Smallest accepted value.
 * @param maximum Largest accepted value.
 * @param[out] value Receives the parsed value on success.
 * @return true when the byte lies within the inclusive bounds.
 */
bool i2ctools_view_input_read_hex(const lv_obj_t *field, uint32_t minimum,
                                  uint32_t maximum, uint32_t *value);
/**
 * @brief Parse hexadecimal bytes separated by whitespace, commas or semicolons.
 * @param text Input text to parse.
 * @param[out] data Destination buffer for parsed bytes.
 * @param capacity Maximum number of bytes accepted by data.
 * @param length Receives the byte count on success.
 * @return false on malformed input or insufficient capacity; data may be partially written.
 */
bool i2ctools_view_input_parse_hex(const char *text, uint8_t *data,
                                   size_t capacity, size_t *length);

#ifdef __cplusplus
}
#endif
