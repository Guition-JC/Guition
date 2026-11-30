#include "i2ctools_view_input.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "desktop_theme.h"

#define EDITOR_PANEL_HEIGHT_PERCENT 64
#define EDITOR_KEYBOARD_HEIGHT_PERCENT 72
#define EDITOR_BOTTOM_GAP 12
#define EDITOR_PADDING 12
#define EDITOR_ROW_GAP 6

#define EDITOR_ACTION_KEY (LV_BUTTONMATRIX_CTRL_CLICK_TRIG | LV_BUTTONMATRIX_CTRL_NO_REPEAT | 1)

static const char *const s_hex_keys[] = {
  "1", "2", "3", "4", "5", "6", "7", "8", "\n",
  "9", "0", "A", "B", "C", "D", "E", "F", "\n",
  LV_SYMBOL_CLOSE, "x", LV_SYMBOL_LEFT, LV_SYMBOL_RIGHT, LV_SYMBOL_BACKSPACE, LV_SYMBOL_OK, "",
};
static const lv_buttonmatrix_ctrl_t s_hex_controls[] = {
  1, 1, 1, 1, 1, 1, 1, 1,
  1, 1, 1, 1, 1, 1, 1, 1,
  EDITOR_ACTION_KEY, 1, 1, 1, 1, EDITOR_ACTION_KEY,
};

static const char *const s_hex_byte_keys[] = {
  "1", "2", "3", "4", "5", "6", "7", "8", "\n",
  "9", "0", "A", "B", "C", "D", "E", "F", "\n",
  "x", " ", ",", ";", LV_SYMBOL_BACKSPACE, "\n",
  LV_SYMBOL_CLOSE, LV_SYMBOL_LEFT, LV_SYMBOL_RIGHT, LV_SYMBOL_OK, "",
};
static const lv_buttonmatrix_ctrl_t s_hex_byte_controls[] = {
  1, 1, 1, 1, 1, 1, 1, 1,
  1, 1, 1, 1, 1, 1, 1, 1,
  1, 2, 1, 1, 1,
  EDITOR_ACTION_KEY, 1, 1, EDITOR_ACTION_KEY,
};

static void finish_editing(lv_event_t *event) {
  i2ctools_view_input_t *input = lv_event_get_user_data(event);
  if (lv_event_get_code(event) == LV_EVENT_READY && input->active_field != NULL) {
    const char *text = lv_textarea_get_text(input->editor);
    if (strcmp(text, lv_textarea_get_text(input->active_field)) != 0) {
      lv_textarea_set_text(input->active_field, text);
    }
  }
  lv_keyboard_set_textarea(input->keyboard, NULL);
  lv_obj_set_hidden(input->overlay, true);
  input->active_field = NULL;
}

static void field_clicked(lv_event_t *event) {
  i2ctools_view_input_t *input = lv_event_get_user_data(event);
  lv_obj_t *field = lv_event_get_current_target_obj(event);
  for (size_t index = 0; index < input->field_count; ++index) {
    if (input->fields[index].field != field) {
      continue;
    }

    const i2ctools_input_mode_t mode = input->fields[index].mode;
    const lv_keyboard_mode_t keyboard_modes[] = {
      [I2CTOOLS_INPUT_DECIMAL] = LV_KEYBOARD_MODE_NUMBER,
      [I2CTOOLS_INPUT_HEX] = LV_KEYBOARD_MODE_USER_1,
      [I2CTOOLS_INPUT_HEX_BYTES] = LV_KEYBOARD_MODE_USER_2,
    };
    input->active_field = field;
    lv_label_set_text(input->title, input->fields[index].title);
    lv_textarea_set_one_line(input->editor, mode != I2CTOOLS_INPUT_HEX_BYTES);
    lv_textarea_set_placeholder_text(input->editor, lv_textarea_get_placeholder_text(field));
    /* The field already contains the validated text. Apply limits to new edits. */
    lv_textarea_set_accepted_chars(input->editor, NULL);
    lv_textarea_set_max_length(input->editor, 0);
    lv_textarea_set_text(input->editor, lv_textarea_get_text(field));
    lv_textarea_set_accepted_chars(input->editor, lv_textarea_get_accepted_chars(field));
    lv_textarea_set_max_length(input->editor, lv_textarea_get_max_length(field));
    lv_keyboard_set_mode(input->keyboard, keyboard_modes[mode]);
    lv_keyboard_set_textarea(input->keyboard, input->editor);
    lv_obj_set_hidden(input->overlay, false);
    lv_obj_move_foreground(input->overlay);
    lv_textarea_set_cursor_pos(input->editor, LV_TEXTAREA_CURSOR_LAST);
    return;
  }
}

void i2ctools_view_input_init(i2ctools_view_input_t *input, lv_obj_t *frame,
                              const lv_font_t *font) {
  lv_obj_t *overlay = lv_obj_create(frame);
  input->overlay = overlay;
  lv_obj_remove_style_all(overlay);
  lv_obj_set_size(overlay, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_color(overlay, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(overlay, LV_OPA_50, 0);
  lv_obj_set_scrollable(overlay, false);
  lv_obj_set_clickable(overlay, true);
  lv_obj_set_hidden(overlay, true);

  lv_obj_t *panel = lv_obj_create(overlay);
  lv_obj_remove_style_all(panel);
  lv_obj_set_size(panel, LV_PCT(100), LV_PCT(EDITOR_PANEL_HEIGHT_PERCENT));
  lv_obj_align(panel, LV_ALIGN_BOTTOM_MID, 0, -EDITOR_BOTTOM_GAP);
  lv_obj_set_style_bg_color(panel, DESKTOP_THEME_COLOR(0xF7FAFD, MONITOR_PANEL), 0);
  lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_all(panel, EDITOR_PADDING, 0);
  lv_obj_set_style_pad_row(panel, EDITOR_ROW_GAP, 0);
  lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_scrollable(panel, false);
  desktop_theme_outline(panel, lv_color_hex(MONITOR_BORDER));

  input->title = lv_label_create(panel);
  const lv_color_t accent = DESKTOP_THEME_COLOR(0x0B4F6C, MONITOR_CYAN);
  lv_obj_set_style_text_color(input->title, accent, 0);
  lv_obj_set_style_text_font(input->title, font, 0);

  input->editor = lv_textarea_create(panel);
  lv_obj_set_width(input->editor, LV_PCT(100));
  lv_obj_set_flex_grow(input->editor, 1);
  lv_obj_set_style_text_font(input->editor, &lv_font_montserrat_18, 0);
  lv_obj_set_style_text_color(input->editor, DESKTOP_THEME_COLOR(0x122033, MONITOR_TEXT), 0);
  lv_obj_set_style_text_color(input->editor, DESKTOP_THEME_COLOR(0x53667B, MONITOR_MUTED),
                              LV_PART_TEXTAREA_PLACEHOLDER);
  lv_obj_set_style_bg_color(input->editor, DESKTOP_THEME_COLOR(0xFFFFFF, MONITOR_SCREEN), 0);
  lv_obj_set_style_border_color(input->editor, accent, LV_STATE_FOCUSED);
  lv_obj_set_style_border_color(input->editor, DESKTOP_THEME_COLOR(0x0B4F6C, MONITOR_BORDER), 0);
  lv_obj_set_style_border_color(input->editor, accent, LV_PART_CURSOR);
  lv_obj_set_style_radius(input->editor, 4, 0);
  lv_obj_set_style_pad_all(input->editor, 8, 0);

  input->keyboard = lv_keyboard_create(panel);
  desktop_theme_style_keyboard(input->keyboard);
  lv_obj_set_size(input->keyboard, LV_PCT(100), LV_PCT(EDITOR_KEYBOARD_HEIGHT_PERCENT));
  lv_obj_set_style_text_font(input->keyboard, &lv_font_montserrat_18, LV_PART_ITEMS);
  lv_obj_set_style_pad_all(input->keyboard, 4, 0);
  lv_obj_set_style_pad_gap(input->keyboard, 5, 0);
  lv_keyboard_set_map(input->keyboard, LV_KEYBOARD_MODE_USER_1, s_hex_keys, s_hex_controls);
  lv_keyboard_set_map(input->keyboard, LV_KEYBOARD_MODE_USER_2, s_hex_byte_keys, s_hex_byte_controls);
  lv_obj_add_event_cb(input->keyboard, finish_editing, LV_EVENT_READY, input);
  lv_obj_add_event_cb(input->keyboard, finish_editing, LV_EVENT_CANCEL, input);
}

void i2ctools_view_input_bind(i2ctools_view_input_t *input, lv_obj_t *field,
                              const char *title, i2ctools_input_mode_t mode) {
  if (input->field_count >= sizeof(input->fields) / sizeof(input->fields[0])) {
    return;
  }
  const size_t index = input->field_count++;
  input->fields[index].field = field;
  input->fields[index].title = title;
  input->fields[index].mode = mode;
  lv_obj_add_event_cb(field, field_clicked, LV_EVENT_CLICKED, input);
}

void i2ctools_view_input_cleanup(i2ctools_view_input_t *input) {
  if (input->overlay != NULL) {
    lv_keyboard_set_textarea(input->keyboard, NULL);
    lv_obj_delete(input->overlay);
  }
  memset(input, 0, sizeof(*input));
}

bool i2ctools_view_input_read_decimal(const lv_obj_t *field, int32_t minimum,
                                      int32_t maximum, int32_t *value) {
  const char *text = lv_textarea_get_text(field);
  if (text == NULL || text[0] == '\0') {
    return false;
  }
  char *end = NULL;
  const long parsed = strtol(text, &end, 10);
  if (end == text || *end != '\0' || parsed < minimum || parsed > maximum) {
    return false;
  }
  *value = (int32_t)parsed;
  return true;
}

bool i2ctools_view_input_read_hex(const lv_obj_t *field, uint32_t minimum,
                                  uint32_t maximum, uint32_t *value) {
  const char *text = lv_textarea_get_text(field);
  if (text == NULL) {
    return false;
  }
  while (isspace((unsigned char)*text)) {
    ++text;
  }
  if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
    text += 2;
  }
  if (!isxdigit((unsigned char)text[0]) ||
      !isxdigit((unsigned char)text[1])) {
    return false;
  }
  const unsigned int high = (unsigned int)(isdigit((unsigned char)text[0])
                                                ? text[0] - '0'
                                                : tolower((unsigned char)text[0]) - 'a' + 10);
  const unsigned int low = (unsigned int)(isdigit((unsigned char)text[1])
                                               ? text[1] - '0'
                                               : tolower((unsigned char)text[1]) - 'a' + 10);
  text += 2;
  while (isspace((unsigned char)*text)) {
    ++text;
  }
  if (*text != '\0') {
    return false;
  }
  const uint32_t parsed = (high << 4) | low;
  if (parsed < minimum || parsed > maximum) {
    return false;
  }
  *value = parsed;
  return true;
}

/**
 * @brief Decode separated two-digit byte tokens into the caller buffer.
 * @param text Text containing byte tokens.
 * @param [out] data Buffer receiving bytes.
 * @param capacity Buffer capacity in bytes.
 * @param [out] length Receives the byte count on success.
 * @return true when all tokens are valid and fit in the buffer.
 */
bool i2ctools_view_input_parse_hex(const char *text, uint8_t *data,
                                   size_t capacity, size_t *length) {
  const char *cursor = text;
  size_t count = 0;
  while (*cursor != '\0') {
    while (isspace((unsigned char)*cursor) || *cursor == ',' ||
           *cursor == ';') {
      ++cursor;
    }
    if (*cursor == '\0') {
      break;
    }
    if (cursor[0] == '0' && (cursor[1] == 'x' || cursor[1] == 'X')) {
      cursor += 2;
    }
    if (!isxdigit((unsigned char)cursor[0]) ||
        !isxdigit((unsigned char)cursor[1])) {
      return false;
    }
    char byte_text[3] = {cursor[0], cursor[1], '\0'};
    char *end = NULL;
    const unsigned long value = strtoul(byte_text, &end, 16);
    if (end != byte_text + 2 || value > UINT8_MAX || count >= capacity) {
      return false;
    }
    data[count++] = (uint8_t)value;
    cursor += 2;
    if (*cursor != '\0' && !isspace((unsigned char)*cursor) &&
        *cursor != ',' && *cursor != ';') {
      return false;
    }
  }
  *length = count;
  return true;
}
