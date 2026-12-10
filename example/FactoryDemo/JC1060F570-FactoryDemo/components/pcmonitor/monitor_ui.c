#include "monitor_ui.h"
#include "monitor_locale.h"
#include "monitor_graphics.h"
#include "monitor_theme.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

enum { HEADER_H = 48, NAV_H = 48, TOUCH = 44, GAP = 8, PAGE_SIZE = 3 };

#define UI_TR(ui, zh, en) ((ui)->chinese ? (zh) : (en))

struct MonitorUi {
    MonitorSnapshot snapshot;
    MonitorPage page;
    MonitorSelection picker;
    MonitorSelectionChanged on_selection;
    void *context;
    char *selection[3];
    char *nic_name;
    size_t probe_page;
    size_t picker_page;
    lv_obj_t *root;
    lv_obj_t *header;
    lv_obj_t *body;
    lv_obj_t *nav;
    lv_obj_t *overlay;
    lv_obj_t *picker_anchor;
    int width;
    int height;
    int inset;
    int body_width;
    const lv_font_t *font;
    bool chinese;
    bool large;
    bool standby;
};

static const MonitorMetric absent_metric = {.label = "—", .value = NAN};
bool monitor_chinese;
static const lv_font_t *s_default_font;
static const lv_font_t *const numeric = &lv_font_montserrat_18;
static const lv_font_t *const digits = &lv_font_montserrat_32;

void monitor_ui_set_style(bool chinese, const lv_font_t *text)
{
    monitor_chinese = chinese;
    s_default_font = text;
}

static void redraw(MonitorUi *ui);
static void render_picker(MonitorUi *ui);

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t background)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_scrollable(obj, false);
    lv_obj_set_clickable(obj, false);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    if (background) {
        lv_obj_set_style_bg_color(obj, lv_color_hex(background), 0);
        lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    }
    return obj;
}

static lv_obj_t *text_at(lv_obj_t *parent, int x, int y, int w, int h, const char *text,
                         const lv_font_t *font, uint32_t color, lv_text_align_t align, bool wrap)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_scrollable(label, false);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(label, align, 0);
    lv_label_set_long_mode(label, wrap ? LV_LABEL_LONG_MODE_WRAP : LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(label, w);
    lv_label_set_text(label, text ? text : "—");
    int label_height = font->line_height;
    if (wrap) {
        lv_point_t size;
        lv_text_get_size(&size, text ? text : "—", font,
                         lv_obj_get_style_text_letter_space(label, 0),
                         lv_obj_get_style_text_line_space(label, 0), w, LV_TEXT_FLAG_NONE);
        label_height = size.y;
    }
    if (label_height > h) {
        lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
        label_height = h;
    }
    lv_obj_set_height(label, label_height);
    lv_obj_set_pos(label, x, y + (h - label_height) / 2);
    return label;
}

static void outline(lv_obj_t *obj, uint32_t color, int radius)
{
    lv_obj_set_style_border_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_border_width(obj, 1, 0);
    lv_obj_set_style_radius(obj, radius, 0);
    lv_obj_set_style_border_post(obj, true, 0);
}

static void dot(lv_obj_t *parent, int x, int y, int size, uint32_t color)
{
    lv_obj_set_style_radius(box(parent, x, y, size, size, color), LV_RADIUS_CIRCLE, 0);
}

static lv_obj_t *button(lv_obj_t *parent, int x, int y, int w, int h, bool bordered,
                        MonitorUi *ui, lv_event_cb_t action, size_t index)
{
    lv_obj_t *obj = box(parent, x, y, w, h, bordered ? MONITOR_PANEL : 0);
    lv_obj_set_clickable(obj, true);
    lv_obj_set_click_focusable(obj, true);
    if (bordered) outline(obj, MONITOR_BORDER, 4);
    if (lv_group_get_default()) lv_group_add_obj(lv_group_get_default(), obj);
    lv_obj_set_style_outline_color(obj, lv_color_hex(MONITOR_CYAN), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_width(obj, 2, LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_pad(obj, -2, LV_STATE_FOCUS_KEY);
    lv_obj_set_style_opa(obj, LV_OPA_50, LV_STATE_DISABLED);
    lv_obj_set_user_data(obj, (void *)(uintptr_t)index);
    lv_obj_add_event_cb(obj, action, LV_EVENT_CLICKED, ui);
    return obj;
}

static size_t clicked_index(lv_event_t *event)
{
    return (size_t)(uintptr_t)lv_obj_get_user_data(lv_event_get_target_obj(event));
}

static bool same(const char *a, const char *b)
{
    return a && b && strcmp(a, b) == 0;
}

static bool visible_device(const MonitorUi *ui, const MonitorDevice *device)
{
    return !device->gpu_id || same(device->gpu_id, ui->selection[MONITOR_SELECT_GPU]);
}

static size_t option_capacity(const MonitorUi *ui, MonitorSelection kind)
{
    switch (kind) {
        case MONITOR_SELECT_GPU: return ui->snapshot.gpu_count;
        case MONITOR_SELECT_DEVICE: return ui->snapshot.device_count;
        case MONITOR_SELECT_INTERFACE: return ui->snapshot.interface_count;
    }
    return 0;
}

static const char *option_id(const MonitorUi *ui, MonitorSelection kind, size_t i)
{
    switch (kind) {
        case MONITOR_SELECT_GPU: return ui->snapshot.gpus[i].id;
        case MONITOR_SELECT_DEVICE:
            return visible_device(ui, &ui->snapshot.devices[i]) ? ui->snapshot.devices[i].id : NULL;
        case MONITOR_SELECT_INTERFACE: return ui->snapshot.interfaces[i].id;
    }
    return NULL;
}

static const char *option_name(const MonitorUi *ui, MonitorSelection kind, size_t i)
{
    const char *name = NULL;
    switch (kind) {
        case MONITOR_SELECT_GPU: name = ui->snapshot.gpus[i].name; break;
        case MONITOR_SELECT_DEVICE: name = ui->snapshot.devices[i].name; break;
        case MONITOR_SELECT_INTERFACE: name = ui->snapshot.interfaces[i].name; break;
    }
    return name ? name : option_id(ui, kind, i);
}

static size_t find_option(const MonitorUi *ui, MonitorSelection kind, const char *id)
{
    size_t count = option_capacity(ui, kind);
    for (size_t i = 0; i < count; ++i) {
        if (same(option_id(ui, kind, i), id)) return i;
    }
    return count;
}

static void replace_string(char **destination, const char *source)
{
    char *copy = source ? lv_strdup(source) : NULL;
    if (source && !copy) return;
    lv_free(*destination);
    *destination = copy;
}

static void set_selection(MonitorUi *ui, MonitorSelection kind, size_t i)
{
    replace_string(&ui->selection[kind], option_id(ui, kind, i));
    if (kind == MONITOR_SELECT_INTERFACE) replace_string(&ui->nic_name, option_name(ui, kind, i));
}

static void reconcile_selection(MonitorUi *ui, MonitorSelection kind)
{
    size_t count = option_capacity(ui, kind);
    size_t current = find_option(ui, kind, ui->selection[kind]);
    if (current < count) {
        if (kind == MONITOR_SELECT_INTERFACE) replace_string(&ui->nic_name, option_name(ui, kind, current));
        return;
    }
    if (kind == MONITOR_SELECT_INTERFACE && ui->selection[kind]) return;
    size_t first = count;
    for (size_t i = 0; i < count; ++i) {
        const char *id = option_id(ui, kind, i);
        if (!id || (kind == MONITOR_SELECT_INTERFACE && !ui->snapshot.interfaces[i].available)) continue;
        if (first == count) first = i;
        else if (kind != MONITOR_SELECT_DEVICE) {
            const char *chosen = option_id(ui, kind, first);
            bool loopback = kind == MONITOR_SELECT_INTERFACE && same(id, "lo");
            bool chosen_loopback = kind == MONITOR_SELECT_INTERFACE && same(chosen, "lo");
            if (!loopback && (chosen_loopback || strcmp(id, chosen) < 0)) first = i;
        }
    }
    if (first < count) set_selection(ui, kind, first);
    else replace_string(&ui->selection[kind], NULL);
}

static const MonitorDevice *selected_device(const MonitorUi *ui)
{
    size_t i = find_option(ui, MONITOR_SELECT_DEVICE, ui->selection[MONITOR_SELECT_DEVICE]);
    return i < ui->snapshot.device_count ? &ui->snapshot.devices[i] : NULL;
}

static const MonitorGpu *selected_gpu(const MonitorUi *ui)
{
    size_t i = find_option(ui, MONITOR_SELECT_GPU, ui->selection[MONITOR_SELECT_GPU]);
    return i < ui->snapshot.gpu_count ? &ui->snapshot.gpus[i] : NULL;
}

static const MonitorInterface *selected_nic(const MonitorUi *ui)
{
    size_t i = find_option(ui, MONITOR_SELECT_INTERFACE, ui->selection[MONITOR_SELECT_INTERFACE]);
    return i < ui->snapshot.interface_count && ui->snapshot.interfaces[i].available
        ? &ui->snapshot.interfaces[i] : NULL;
}

static const MonitorMetric *sensor(const MonitorDevice *device, bool fan, size_t index)
{
    if (!device) return &absent_metric;
    if (fan) return index < device->fan_count ? &device->fans[index] : &absent_metric;
    return index < device->temperature_count ? &device->temperatures[index] : &absent_metric;
}

static const char *unreported(const MonitorUi *ui)
{
    return ui->snapshot.updated_at ? UI_TR(ui, "未上报", "N/A") : UI_TR(ui, "无最近读数", "No data");
}

static const char *stale(const MonitorUi *ui)
{
    return ui->snapshot.connection == MONITOR_OFFLINE && ui->snapshot.updated_at ? UI_TR(ui, " · 上次", " · Last") : "";
}

static void heading(const MonitorUi *ui, lv_obj_t *parent, int x, int y, int w, int h, const char *title, const char *suffix)
{
    char text[224];
    snprintf(text, sizeof(text), "%s%s", title, suffix);
    text_at(parent, x, y, w, h, text, ui->font, MONITOR_TEXT, LV_TEXT_ALIGN_LEFT, false);
}

static void format_bytes(double value, bool rate, char *number, size_t capacity,
                         char *unit, size_t unit_capacity)
{
    static const char *const units[] = {"B", "kB", "MB", "GB", "TB"};
    size_t index = 0;
    while (index + 1 < sizeof(units) / sizeof(*units) && value >= 1000.0) {
        value /= 1000.0;
        ++index;
    }
    snprintf(number, capacity, index ? "%.2f" : "%.0f", value);
    snprintf(unit, unit_capacity, "%s%s", units[index], rate ? "/s" : "");
}

static int text_width(lv_obj_t *parent, const char *text, const lv_font_t *font)
{
    lv_point_t size;
    lv_text_get_size(&size, text, font, lv_obj_get_style_text_letter_space(parent, 0),
                     lv_obj_get_style_text_line_space(parent, 0), LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return size.x;
}

static void reading(lv_obj_t *parent, int x, int y, int w, int h, const char *number,
                    const char *unit, const lv_font_t *font, lv_text_align_t align)
{
    if (!unit || !*unit) {
        text_at(parent, x, y, w, h, number, font, MONITOR_TEXT, align, false);
        return;
    }
    const lv_font_t *unit_font = lv_font_get_default();
    int unit_width = text_width(parent, unit, unit_font) + 1;
    int number_width = text_width(parent, number, font) + 1;
    if (number_width > w - unit_width - 8) number_width = w - unit_width - 8;
    int rest = w - number_width - unit_width - 8;
    if (align == LV_TEXT_ALIGN_RIGHT) x += rest;
    else if (align == LV_TEXT_ALIGN_CENTER) x += rest / 2;
    text_at(parent, x, y, number_width, h, number, font, MONITOR_TEXT, LV_TEXT_ALIGN_RIGHT, false);
    text_at(parent, x + number_width + 8, y + (font->line_height - unit_font->line_height) / 3,
            unit_width, h, unit, unit_font, MONITOR_MUTED, LV_TEXT_ALIGN_LEFT, false);
}

static void metric_value(const MonitorUi *ui, lv_obj_t *parent, int x, int y, int w, int h,
                         const MonitorMetric *metric, const char *unit, const lv_font_t *font,
                         lv_text_align_t align)
{
    if (!isfinite(metric->value)) {
        text_at(parent, x, y, w, h, unreported(ui), ui->font, MONITOR_MUTED, align, false);
        return;
    }
    char number[32];
    snprintf(number, sizeof(number), "%g", metric->value);
    reading(parent, x, y, w, h, number, unit, font, align);
}

static void bytes_value(const MonitorUi *ui, lv_obj_t *parent, int x, int y, int w, int h,
                        double value, bool rate, bool empty_dash, lv_text_align_t align)
{
    if (!isfinite(value)) {
        text_at(parent, x, y, w, h, empty_dash ? "—" : unreported(ui), ui->font,
                MONITOR_MUTED, align, false);
        return;
    }
    char number[32];
    char unit[8];
    format_bytes(value, rate, number, sizeof(number), unit, sizeof(unit));
    reading(parent, x, y, w, h, number, unit, numeric, align);
}

static void network_rate(const MonitorUi *ui, lv_obj_t *panel, int x, int y, int w, int h,
                         double value, bool receive)
{
    text_at(panel, x, y, 62, h, receive ? UI_TR(ui, "↓ 接收", "↓ RX") : UI_TR(ui, "↑ 发送", "↑ TX"), ui->font,
            receive ? MONITOR_CYAN : MONITOR_AMBER, LV_TEXT_ALIGN_LEFT, false);
    bytes_value(ui, panel, x + 62, y, w - 62, h, value, true, false, LV_TEXT_ALIGN_RIGHT);
}

static void time_axis(const MonitorUi *ui, lv_obj_t *parent, int x, int y, int w)
{
    text_at(parent, x, y, 70, 20, "−60 s", ui->font, MONITOR_MUTED, LV_TEXT_ALIGN_LEFT, false);
    text_at(parent, x + w / 2 - 35, y, 70, 20, "−30 s", ui->font, MONITOR_MUTED, LV_TEXT_ALIGN_CENTER, false);
    text_at(parent, x + w - 70, y, 70, 20, UI_TR(ui, "现在", "Now"), ui->font, MONITOR_MUTED, LV_TEXT_ALIGN_RIGHT, false);
}

static void trend(const MonitorUi *ui, lv_obj_t *parent, int x, int y, int w, int h, const MonitorMetric *metric,
                  const char *name, const char *unit, double min, double max, double divisor,
                  uint32_t color, bool dashed, bool axis)
{
    if (dashed) {
        for (int i = 0; i < 3; ++i) box(parent, x + i * 8, y + 11, 4, 2, color);
    } else {
        box(parent, x, y + 11, 20, 2, color);
    }
    char legend[224];
    snprintf(legend, sizeof(legend), "%s  %s", name, unit);
    text_at(parent, x + 28, y, w - 28, 24, legend, ui->font, color, LV_TEXT_ALIGN_LEFT, false);
    const int plot_top = y + 30;
    const int plot_height = h - 36 - (axis ? 20 : 0);
    lv_obj_t *plot = box(parent, x + 48, plot_top, w - 48, plot_height, 0);
    monitor_draw_plot(plot, &metric->history, min, max, divisor, color, dashed);
    for (int i = 0; i < 3; ++i) {
        char label[24];
        snprintf(label, sizeof(label), "%g", max - (max - min) * i / 2);
        text_at(parent, x, plot_top + (plot_height - 1) * i / 2 - 10, 43, 20,
                label, ui->font, MONITOR_MUTED, LV_TEXT_ALIGN_RIGHT, false);
    }
    if (axis) time_axis(ui, parent, x + 48, y + h - 20, w - 48);
}

static void open_picker(lv_event_t *event);
static void select_probe(lv_event_t *event);
static void change_probe_page(lv_event_t *event);

static void chevron(lv_obj_t *obj, int width, int height)
{
    text_at(obj, width - 23, 0, 16, height, LV_SYMBOL_DOWN,
            &lv_font_montserrat_14, MONITOR_CYAN, LV_TEXT_ALIGN_CENTER, false);
}

static void picker_button(MonitorUi *ui, lv_obj_t *parent, int x, int y, int w,
                          MonitorSelection kind, const char *name, bool bordered)
{
    lv_obj_t *obj = button(parent, x, y, w, TOUCH, bordered, ui, open_picker, kind);
    ui->picker_anchor = obj;
    const int label_width = w - 36;
    text_at(obj, bordered ? 12 : 0, 0, label_width, TOUCH, name, ui->font, MONITOR_TEXT,
            bordered ? LV_TEXT_ALIGN_LEFT : LV_TEXT_ALIGN_RIGHT, bordered);
    chevron(obj, w, TOUCH);
}

static void render_overview(MonitorUi *ui)
{
    const int width = ui->body_width;
    const int narrow_column = width * 32 / 97;
    const int middle_column = width - 2 * narrow_column;
    const int small_columns[] = {narrow_column, middle_column, narrow_column};
    const MonitorGpu *gpu = selected_gpu(ui);
    const MonitorMetric *loads[] = {
        &ui->snapshot.cpu, gpu ? &gpu->load : &absent_metric, &ui->snapshot.memory,
    };
    const char *const load_names[] = {"CPU", "GPU", UI_TR(ui, "内存", "Memory")};
    const int extra_gap = ui->standby ? (HEADER_H + NAV_H) / (ui->large ? 4 : 3) : 0;
    lv_obj_t *gauges = box(ui->body, ui->inset, GAP + extra_gap, width, 212, 0);
    monitor_draw_bezel(gauges);
    int small_x = 0;
    for (int i = 0; i < 3; ++i) {
        int card_width = small_columns[i];
        int x = small_x;
        small_x += small_columns[i];
        if (ui->large) {
            int left = i * width / 3;
            int right = (i + 1) * width / 3;
            card_width = i == 1 ? 264 : 256;
            x = left + (right - left - card_width) / 2;
        }
        heading(ui, gauges, x + 16, 0, card_width - (i == 1 ? 112 : 32), 48, load_names[i], stale(ui));
        bool frequency = i == 1 && gpu && gpu->frequency;
        if (i == 1) {
            const char *gpu_name = gpu ? (gpu->name ? gpu->name : gpu->id) : "—";
            if (ui->standby) {
                text_at(gauges, x + card_width - 104, 2, 96, TOUCH, gpu_name,
                        ui->font, MONITOR_TEXT, LV_TEXT_ALIGN_RIGHT, false);
            } else {
                picker_button(ui, gauges, x + card_width - 104, 2, 96,
                              MONITOR_SELECT_GPU, gpu_name, false);
            }
        }
        lv_obj_t *dial = box(gauges, x + (card_width - 164) / 2, 46, 164, 148, 0);
        if (!frequency) {
            monitor_draw_dial(dial, loads[i]->value);
            text_at(dial, 20, 128, 18, 20, "0", ui->font, MONITOR_MUTED, LV_TEXT_ALIGN_CENTER, false);
            text_at(dial, 104, 128, 38, 20, "100", ui->font, MONITOR_MUTED, LV_TEXT_ALIGN_CENTER, false);
        }
        if (isfinite(loads[i]->value)) {
            if (frequency) {
                metric_value(ui, dial, 0, 60, 164, 44, loads[i], "MHz", digits, LV_TEXT_ALIGN_CENTER);
            } else {
                char value[32];
                snprintf(value, sizeof(value), "%g%%", loads[i]->value);
                text_at(dial, 0, 60, 164, 44, value, digits, MONITOR_TEXT, LV_TEXT_ALIGN_CENTER, false);
            }
        } else {
            text_at(dial, 0, 60, 164, 44, unreported(ui), ui->font, MONITOR_MUTED,
                    LV_TEXT_ALIGN_CENTER, false);
        }
    }

    const MonitorDevice *cpu = NULL;
    size_t cpu_index = find_option(ui, MONITOR_SELECT_DEVICE, "cpu");
    if (cpu_index < ui->snapshot.device_count) cpu = &ui->snapshot.devices[cpu_index];
    const MonitorMetric *sensors[] = {sensor(cpu, false, 0), sensor(cpu, true, 0)};
    const char *const titles[] = {UI_TR(ui, "温度", "Temp"), UI_TR(ui, "风扇转速", "Fan RPM"), UI_TR(ui, "网络", "Network")};
    const MonitorInterface *nic = selected_nic(ui);
    int panel_height = ui->large ? 92 : 144;
    int column = (width - 2 * GAP) / 3;
    int pad = ui->large ? 16 : 12;
    for (int i = 0; i < 3; ++i) {
        int panel_width = i == 2 ? width - 2 * (column + GAP) : column;
        lv_obj_t *panel = box(ui->body, ui->inset + i * (column + GAP), 228 + 2 * extra_gap, panel_width,
                              panel_height, ui->large ? MONITOR_PANEL : 0);
        if (!ui->large) monitor_draw_bezel(panel);
        const char *suffix = stale(ui);
        int title_width = i == 2 ? (*suffix ? 111 : 86) : (*suffix ? 144 : 114);
        heading(ui, panel, pad, ui->large ? 9 : 0, title_width, ui->large ? 24 : 48, titles[i], suffix);
        const char *source = i == 2 ? ui->nic_name : sensors[i]->label;
        if (i == 2) {
            int label_x = pad + title_width + GAP;
            text_at(panel, label_x, 2, panel_width - pad - label_x, ui->large ? 39 : 44,
                    source, ui->font, MONITOR_MUTED, LV_TEXT_ALIGN_RIGHT, true);
            network_rate(ui, panel, pad, ui->large ? 37 : 52, panel_width - 2 * pad,
                         ui->large ? 25 : 40, nic ? nic->receive.value : NAN, true);
            network_rate(ui, panel, pad, ui->large ? 62 : 92, panel_width - 2 * pad,
                         ui->large ? 25 : 40, nic ? nic->send.value : NAN, false);
        } else {
            int label_x = ui->large ? pad : pad + title_width;
            text_at(panel, label_x, ui->large ? 48 : 0,
                    ui->large ? 140 : panel_width - pad - label_x, ui->large ? 36 : 48,
                    source, ui->font, MONITOR_MUTED,
                    ui->large ? LV_TEXT_ALIGN_LEFT : LV_TEXT_ALIGN_RIGHT, false);
            int reading_x = ui->large ? panel_width / 2 : pad;
            metric_value(ui, panel, reading_x, 48, panel_width - reading_x - pad,
                         ui->large ? 36 : 72, sensors[i], i == 0 ? "°C" : "RPM",
                         ui->large ? numeric : digits, ui->large ? LV_TEXT_ALIGN_RIGHT : LV_TEXT_ALIGN_LEFT);
        }
    }

    if (ui->large) {
        lv_obj_t *history = box(ui->body, ui->inset, 328 + 3 * extra_gap, width, 164, MONITOR_PANEL);
        heading(ui, history, 16, 10, width - 32, 24, UI_TR(ui, "负载 · 最近 60 秒", "Load · Last 60s"), stale(ui));
        const int track_width = (width - 64) / 3;
        for (int i = 0; i < 3; ++i) {
            bool frequency = i == 1 && gpu && gpu->frequency;
            trend(ui, history, 16 + i * (track_width + 16), 37, track_width, 115,
                  loads[i], load_names[i], frequency ? "MHz" : "%", 0, frequency ? 1600 : 100, 1,
                  MONITOR_CYAN, false, true);
        }
    }

    if (ui->standby) {
        char updated[48];
        snprintf(updated, sizeof(updated), "%s %s", UI_TR(ui, "最后更新", "Last updated"),
                 ui->snapshot.updated_at ? ui->snapshot.updated_at : "—");
        text_at(ui->body, ui->inset, ui->height - 32, width, 24, updated,
                ui->font, MONITOR_MUTED, LV_TEXT_ALIGN_RIGHT, false);
    }
}

static size_t probe_rows(const MonitorDevice *device)
{
    size_t count = device->temperature_count > device->fan_count ? device->temperature_count : device->fan_count;
    return count ? count : 1;
}

static size_t probe_row_count(const MonitorUi *ui)
{
    size_t count = 0;
    for (size_t i = 0; i < ui->snapshot.device_count; ++i) {
        const MonitorDevice *device = &ui->snapshot.devices[i];
        if (visible_device(ui, device)) count += probe_rows(device);
    }
    return count;
}

static size_t pages_for(size_t count)
{
    return count ? 1 + (count - 1) / PAGE_SIZE : 1;
}

static void pager(MonitorUi *ui, lv_obj_t *parent, int x, int y, size_t index, size_t count,
                  lv_event_cb_t action)
{
    lv_obj_t *previous = button(parent, x, y, 62, TOUCH, true, ui, action, index ? index - 1 : 0);
    lv_obj_t *next = button(parent, x + 106, y, 62, TOUCH, true, ui, action, index + 1);
    text_at(previous, 0, 0, 60, TOUCH, UI_TR(ui, "上一页", "Prev"), ui->font, MONITOR_TEXT, LV_TEXT_ALIGN_CENTER, false);
    text_at(next, 0, 0, 60, TOUCH, UI_TR(ui, "下一页", "Next"), ui->font, MONITOR_TEXT, LV_TEXT_ALIGN_CENTER, false);
    if (index == 0) lv_obj_add_state(previous, LV_STATE_DISABLED);
    if (index + 1 >= count) lv_obj_add_state(next, LV_STATE_DISABLED);
    char value[44];
    snprintf(value, sizeof(value), "%zu / %zu", index + 1, count);
    text_at(parent, x + 65, y, 38, TOUCH, value, ui->font, MONITOR_MUTED, LV_TEXT_ALIGN_CENTER, false);
}

static void probe_metric(MonitorUi *ui, lv_obj_t *card, int x, int y, int w,
                         const MonitorMetric *metric, bool fan)
{
    if (metric == &absent_metric) return;
    if (!ui->large) {
        text_at(card, x, y, w, 20, fan ? UI_TR(ui, "风扇转速", "Fan RPM") : UI_TR(ui, "温度", "Temp"), ui->font, MONITOR_MUTED,
                LV_TEXT_ALIGN_LEFT, false);
        y += 24;
    }
    text_at(card, x, y, w / 2, 28, metric->label, ui->font, MONITOR_MUTED, LV_TEXT_ALIGN_LEFT, false);
    metric_value(ui, card, x + w / 2, y, w - w / 2, 28, metric, fan ? "RPM" : "°C",
                 numeric, LV_TEXT_ALIGN_RIGHT);
}

static void probe_card(MonitorUi *ui, int x, int y, int w, int h, size_t device_index, size_t probe_index)
{
    const MonitorDevice *device = &ui->snapshot.devices[device_index];
    lv_obj_t *card = button(ui->body, x, y, w, h, false, ui, select_probe, device_index);
    lv_obj_set_style_bg_color(card, lv_color_hex(MONITOR_PANEL), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);

    char name[192];
    const char *label = option_name(ui, MONITOR_SELECT_DEVICE, device_index);
    if (probe_rows(device) > 1) {
        snprintf(name, sizeof(name), "%s · %zu/%zu%s", label, probe_index + 1, probe_rows(device), stale(ui));
    } else {
        snprintf(name, sizeof(name), "%s%s", label, stale(ui));
    }
    heading(ui, card, 16, ui->large ? 8 : 20, ui->large ? w - 136 : 184, 24, name, "");
    const bool selected = same(ui->selection[MONITOR_SELECT_DEVICE], device->id);
    if (selected) {
        int label_x = ui->large ? w - 102 : 16;
        int label_y = ui->large ? 10 : 48;
        dot(card, label_x, label_y + 4, 10, MONITOR_CYAN);
        text_at(card, label_x + 15, label_y, 77, 20, UI_TR(ui, "当前设备", "Current"), ui->font, MONITOR_CYAN,
                LV_TEXT_ALIGN_LEFT, false);
    } else if (device->gpu_id) {
        text_at(card, ui->large ? w - 118 : 16, ui->large ? 8 : 48, 102, 24, device->gpu_id,
                ui->font, MONITOR_MUTED, ui->large ? LV_TEXT_ALIGN_RIGHT : LV_TEXT_ALIGN_LEFT, false);
    }

    const MonitorMetric *temperature = sensor(device, false, probe_index);
    const MonitorMetric *fan = sensor(device, true, probe_index);
    if (ui->large) {
        probe_metric(ui, card, 16, 36, w - 32, temperature, false);
        probe_metric(ui, card, 16, temperature == &absent_metric ? 36 : 68, w - 32, fan, true);
    } else {
        int column = (w - 252) / 2;
        probe_metric(ui, card, 220, 21, column, temperature, false);
        probe_metric(ui, card, 220 + column + 16, 21, column, fan, true);
    }
}

static void render_cooling(MonitorUi *ui)
{
    int width = ui->body_width;
    int list_width = ui->large ? 336 : width;
    int picker_width = ui->large ? 224 : 192;
    int picker_x = ui->inset + width - picker_width;
    size_t count = pages_for(probe_row_count(ui));
    if (ui->probe_page >= count) ui->probe_page = count - 1;
    int pager_x = picker_x - 184;
    heading(ui, ui->body, ui->inset, GAP, (count > 1 ? pager_x : picker_x) - ui->inset - 8,
            TOUCH, UI_TR(ui, "散热探头", "Sensors"), "");
    if (count > 1) pager(ui, ui->body, pager_x, GAP, ui->probe_page, count, change_probe_page);
    const MonitorDevice *device = selected_device(ui);
    picker_button(ui, ui->body, picker_x, GAP, picker_width, MONITOR_SELECT_DEVICE,
                  device ? (device->name ? device->name : device->id) : "—", true);

    size_t first = ui->probe_page * PAGE_SIZE;
    size_t row = 0;
    int card_height = ui->large ? 104 : 96;
    for (size_t i = 0; i < ui->snapshot.device_count && row < first + PAGE_SIZE; ++i) {
        const MonitorDevice *item = &ui->snapshot.devices[i];
        if (!visible_device(ui, item)) continue;
        for (size_t j = 0; j < probe_rows(item) && row < first + PAGE_SIZE; ++j, ++row) {
            if (row < first) continue;
            probe_card(ui, ui->inset, 60 + (int)(row - first) * (card_height + GAP),
                       list_width, card_height, i, j);
        }
    }

    if (ui->large) {
        int history_width = width - list_width - GAP;
        lv_obj_t *history = box(ui->body, ui->inset + list_width + GAP, 60, history_width, 432, MONITOR_PANEL);
        const MonitorMetric *temperature = sensor(device, false, 0);
        const MonitorMetric *fan = sensor(device, true, 0);
        char title[192];
        char temp_legend[192];
        char fan_legend[192];
        snprintf(title, sizeof(title), UI_TR(ui, "%s · 最近 60 秒", "%s · Last 60s"), device ? (device->name ? device->name : device->id) : UI_TR(ui, "散热", "Cooling"));
        snprintf(temp_legend, sizeof(temp_legend), UI_TR(ui, "温度 · %s", "Temp · %s"), temperature->label ? temperature->label : "—");
        snprintf(fan_legend, sizeof(fan_legend), UI_TR(ui, "风扇转速 · %s", "Fan RPM · %s"), fan->label ? fan->label : "—");
        heading(ui, history, 16, 12, history_width - 32, 24, title, stale(ui));
        trend(ui, history, 16, 44, history_width - 32, 172, temperature, temp_legend,
              "°C", device && same(device->id, "cpu") ? 40 : 0, 80, 1, MONITOR_CYAN, false, false);
        trend(ui, history, 16, 224, history_width - 32, 172, fan, fan_legend,
              "RPM", 0, 3000, 1, MONITOR_AMBER, false, false);
        time_axis(ui, history, 64, 402, history_width - 80);
    }
}

static double peak(const MonitorMetric *metric)
{
    double value = NAN;
    for (size_t i = 0; i < metric->history.count; ++i) {
        const MonitorPoint *point = &metric->history.points[i];
        if (point->age_ms <= 60000 && isfinite(point->value)) value = fmax(value, point->value);
    }
    return value;
}

static void rate_trend(const MonitorUi *ui, lv_obj_t *history, int x, int y, int w, int h,
                       const MonitorMetric *metric, bool receive, bool reference)
{
    static const char *const units[] = {"B/s", "kB/s", "MB/s", "GB/s", "TB/s"};
    size_t scale = receive ? 2 : 1;
    double divisor = receive ? 1e6 : 1e3;
    double max = receive ? 160 : 320;
    if (!reference) {
        double highest = peak(metric);
        max = 1;
        if (highest > 0) {
            divisor = 1;
            scale = 0;
            while (highest / divisor >= 1000 && scale + 1 < sizeof(units) / sizeof(*units)) {
                divisor *= 1000;
                ++scale;
            }
            double value = highest / divisor;
            double step = pow(10, floor(log10(value)));
            max = ceil(value / step) * step;
        }
    }
    trend(ui, history, x, y, w, h, metric, receive ? UI_TR(ui, "↓ 接收", "↓ RX") : UI_TR(ui, "↑ 发送", "↑ TX"), units[scale],
          0, max, divisor, receive ? MONITOR_CYAN : MONITOR_AMBER, !receive, false);
}

static void render_network(MonitorUi *ui)
{
    const MonitorInterface *nic = selected_nic(ui);
    const MonitorMetric *receive = nic ? &nic->receive : &absent_metric;
    const MonitorMetric *send = nic ? &nic->send : &absent_metric;
    int width = ui->body_width;
    int inset = ui->inset;
    int picker_width = ui->large ? 288 : 240;
    if (ui->nic_name && text_width(ui->body, ui->nic_name, ui->font) > picker_width - 36) picker_width = 392;
    heading(ui, ui->body, inset, GAP, width - picker_width - GAP, TOUCH,
            ui->nic_name && !nic ? UI_TR(ui, "网络流量 · 网卡未上报", "Network · Interface missing") : UI_TR(ui, "网络流量", "Network traffic"), "");
    picker_button(ui, ui->body, inset + width - picker_width, GAP, picker_width,
                  MONITOR_SELECT_INTERFACE, ui->nic_name, true);

    int panel_w = (width - GAP) / 2;
    int pad = ui->large ? 16 : 12;
    lv_obj_t *rx_panel = box(ui->body, inset, 60, panel_w, 64, MONITOR_PANEL);
    lv_obj_t *tx_panel = box(ui->body, inset + panel_w + GAP, 60, width - panel_w - GAP, 64, MONITOR_PANEL);
    network_rate(ui, rx_panel, pad, 0, panel_w - 2 * pad, 64, receive->value, true);
    network_rate(ui, tx_panel, pad, 0, width - panel_w - GAP - 2 * pad, 64, send->value, false);
    if (*stale(ui)) text_at(ui->body, inset + width / 2 - 25, 60, 50, 20, UI_TR(ui, "上次", "Last"), ui->font,
                            MONITOR_MUTED, LV_TEXT_ALIGN_CENTER, false);

    lv_obj_t *history = box(ui->body, inset, 132, width, ui->large ? 284 : 240, MONITOR_PANEL);
    heading(ui, history, pad, 12, width - 2 * pad, 24, UI_TR(ui, "最近 60 秒", "Last 60s"), "");
    int track_h = ui->large ? 102 : 80;
    bool reference = !nic || same(nic->id, "eth0");
    rate_trend(ui, history, pad, 38, width - 2 * pad, track_h, receive, true, reference);
    rate_trend(ui, history, pad, 42 + track_h, width - 2 * pad, track_h, send, false, reference);
    time_axis(ui, history, pad + 48, 46 + 2 * track_h, width - 2 * pad - 48);

    if (ui->large) {
        const char *const names[] = {UI_TR(ui, "↓ 60 秒接收峰值", "↓ RX peak · 60s"), UI_TR(ui, "↑ 60 秒发送峰值", "↑ TX peak · 60s"), UI_TR(ui, "↓ 累计接收", "↓ Total RX"), UI_TR(ui, "↑ 累计发送", "↑ Total TX")};
        const double values[] = {peak(receive), peak(send), nic ? nic->total_receive : NAN, nic ? nic->total_send : NAN};
        int card_width = (width - 3 * GAP) / 4;
        for (int i = 0; i < 4; ++i) {
            int w = i == 3 ? width - 3 * (card_width + GAP) : card_width;
            lv_obj_t *card = box(ui->body, inset + i * (card_width + GAP), 424, w, 68, MONITOR_PANEL);
            char label[64];
            snprintf(label, sizeof(label), "%s%s", names[i], stale(ui));
            text_at(card, 12, 6, w - 24, 23, label, ui->font, i % 2 ? MONITOR_AMBER : MONITOR_CYAN,
                    LV_TEXT_ALIGN_LEFT, false);
            bytes_value(ui, card, 12, 29, w - 24, 28, values[i], i < 2, true, LV_TEXT_ALIGN_LEFT);
        }
    }
}

static void select_page(lv_event_t *event)
{
    MonitorUi *ui = lv_event_get_user_data(event);
    monitor_ui_show(ui, (MonitorPage)clicked_index(event));
    lv_group_t *group = lv_group_get_default();
    if (group) lv_group_focus_obj(lv_obj_get_child(ui->nav, ui->page));
}

static void render_header(MonitorUi *ui)
{
    const MonitorSnapshot *snapshot = &ui->snapshot;
    const char *const status_names[] = {
        UI_TR(ui, "连接中", "Linking"), UI_TR(ui, "在线", "Online"),
        UI_TR(ui, "断线", "Offline"),
    };
    uint32_t color = snapshot->connection == MONITOR_ONLINE ? MONITOR_CYAN
        : snapshot->connection == MONITOR_OFFLINE ? MONITOR_OFFLINE_COLOR : MONITOR_MUTED;
    const char *name = snapshot->hostname ? snapshot->hostname : "—";
    int host_width = text_width(ui->header, name, ui->font) + 1;
    if (host_width > ui->width - 488) host_width = ui->width - 488;
    text_at(ui->header, 24, 0, host_width, HEADER_H, name, ui->font, MONITOR_TEXT, LV_TEXT_ALIGN_LEFT, false);
    dot(ui->header, 48 + host_width, 20, 8, color);
    text_at(ui->header, 64 + host_width, 0, 68, HEADER_H, status_names[snapshot->connection],
            ui->font, snapshot->connection == MONITOR_ONLINE ? MONITOR_TEXT : color, LV_TEXT_ALIGN_LEFT, false);
    text_at(ui->header, ui->width - 363, 0, 72, HEADER_H, UI_TR(ui, "最后更新", "Updated"), ui->font, MONITOR_MUTED,
            LV_TEXT_ALIGN_RIGHT, false);
    text_at(ui->header, ui->width - 276, 0, 80, HEADER_H, snapshot->updated_at, lv_font_get_default(),
            MONITOR_TEXT, LV_TEXT_ALIGN_RIGHT, false);
}

static void render_nav(MonitorUi *ui)
{
    const char *const page_names[] = {
        UI_TR(ui, "总览", "Overview"), UI_TR(ui, "散热", "Cooling"),
        UI_TR(ui, "网络", "Network"),
    };
    for (int i = 0; i < 3; ++i) {
        int x = i * ui->width / 3;
        int w = (i + 1) * ui->width / 3 - x;
        lv_obj_t *item = button(ui->nav, x, 0, w, NAV_H, false, ui, select_page, i);
        bool selected = ui->page == (MonitorPage)i;
        if (selected) box(item, (w - 32) / 2, 0, 32, 4, MONITOR_CYAN);
        text_at(item, 0, 0, w, NAV_H, page_names[i], ui->font,
                selected ? MONITOR_TEXT : MONITOR_MUTED, LV_TEXT_ALIGN_CENTER, false);
    }
}

void monitor_ui_dismiss_picker(MonitorUi *ui)
{
    if (!ui->overlay) return;
    lv_obj_delete(ui->overlay);
    ui->overlay = NULL;
    if (lv_group_get_default()) lv_group_focus_obj(ui->picker_anchor);
}

static void dismiss_picker(lv_event_t *event)
{
    monitor_ui_dismiss_picker(lv_event_get_user_data(event));
}

static void picker_key(lv_event_t *event)
{
    if (lv_event_get_key(event) == LV_KEY_ESC) dismiss_picker(event);
}

static bool shown_option(const MonitorUi *ui, size_t i)
{
    const char *id = option_id(ui, ui->picker, i);
    return id && (ui->picker != MONITOR_SELECT_INTERFACE || ui->snapshot.interfaces[i].available ||
                  same(id, ui->selection[MONITOR_SELECT_INTERFACE]));
}

static void choose_option(MonitorUi *ui, MonitorSelection kind, size_t index,
                          bool preserve_probe_page, bool notify)
{
    if (kind < MONITOR_SELECT_GPU || kind > MONITOR_SELECT_INTERFACE) return;
    const char *next = option_id(ui, kind, index);
    bool changed = !same(ui->selection[kind], next);
    bool picker_was_open = ui->overlay != NULL;
    set_selection(ui, kind, index);
    if (kind == MONITOR_SELECT_GPU) reconcile_selection(ui, MONITOR_SELECT_DEVICE);
    if (kind == MONITOR_SELECT_DEVICE && !preserve_probe_page) {
        size_t before = 0;
        for (size_t i = 0; i < index; ++i) {
            const MonitorDevice *device = &ui->snapshot.devices[i];
            if (visible_device(ui, device)) before += probe_rows(device);
        }
        ui->probe_page = before / PAGE_SIZE;
    }
    redraw(ui);
    if (picker_was_open && lv_group_get_default()) lv_group_focus_obj(ui->picker_anchor);
    if (notify && changed && ui->on_selection && same(ui->selection[kind], next)) {
        /* Use an independent ID during the callback, which may submit a snapshot. */
        char *id = lv_strdup(ui->selection[kind]);
        if (id) {
            ui->on_selection(kind, id, ui->context);
            lv_free(id);
        }
    }
}

static void select_probe(lv_event_t *event)
{
    choose_option(lv_event_get_user_data(event), MONITOR_SELECT_DEVICE, clicked_index(event), true, true);
}

static void select_option(lv_event_t *event)
{
    MonitorUi *ui = lv_event_get_user_data(event);
    choose_option(ui, ui->picker, clicked_index(event), false, true);
}

static void change_probe_page(lv_event_t *event)
{
    MonitorUi *ui = lv_event_get_user_data(event);
    size_t index = clicked_index(event);
    if (index >= pages_for(probe_row_count(ui))) return;
    ui->probe_page = index;
    redraw(ui);
}

static void change_picker_page(lv_event_t *event)
{
    MonitorUi *ui = lv_event_get_user_data(event);
    ui->picker_page = clicked_index(event);
    render_picker(ui);
}

static void render_picker(MonitorUi *ui)
{
    const int capacity = ui->body_width;
    lv_obj_t *anchor = ui->picker_anchor;
    if (ui->overlay) lv_obj_delete(ui->overlay);
    size_t count = 0;
    size_t limit = option_capacity(ui, ui->picker);
    int widest = 0;
    for (size_t i = 0; i < limit; ++i) {
        if (!shown_option(ui, i)) continue;
        ++count;
        int name_width = text_width(ui->body, option_name(ui, ui->picker, i), ui->font) + 64;
        if (name_width > widest) widest = name_width;
    }
    if (!count) {
        ui->overlay = NULL;
        return;
    }
    size_t total_pages = pages_for(count);
    if (ui->picker_page >= total_pages) ui->picker_page = total_pages - 1;
    size_t first = ui->picker_page * PAGE_SIZE;
    size_t visible = count - first;
    if (visible > PAGE_SIZE) visible = PAGE_SIZE;

    lv_obj_update_layout(anchor);
    lv_area_t coords;
    lv_obj_get_coords(anchor, &coords);
    int w = lv_obj_get_width(anchor);
    if (w < 156) w = 156;
    if (w < widest) w = widest;
    if (w > 392) w = 392;
    int h = 16 + (int)visible * TOUCH + ((int)visible - 1) * GAP;
    if (total_pages > 1) {
        if (w < 186) w = 186;
        h += TOUCH + GAP;
    }
    int x = coords.x2 + 1 - w;
    int y = coords.y2 + 1 - HEADER_H + 4;
    int body_height = ui->height - HEADER_H - NAV_H;
    if (x < ui->inset) x = ui->inset;
    if (x + w > ui->inset + capacity) x = ui->inset + capacity - w;
    if (y + h > body_height) y = body_height - h;

    ui->overlay = button(ui->body, 0, 0, ui->width, body_height, false, ui, dismiss_picker, 0);
    lv_group_remove_obj(ui->overlay);
    lv_obj_t *popup = box(ui->overlay, x, y, w, h, MONITOR_PANEL);
    outline(popup, MONITOR_BORDER, 4);
    lv_obj_set_clickable(popup, true);
    size_t row = 0;
    lv_obj_t *first_option = NULL;
    lv_obj_t *selected_option = NULL;
    for (size_t i = 0, pos = 0; i < limit && row < visible; ++i) {
        if (!shown_option(ui, i) || pos++ < first) continue;
        bool selected = same(option_id(ui, ui->picker, i), ui->selection[ui->picker]);
        lv_obj_t *option = button(popup, 7, 7 + (int)row * (TOUCH + GAP), w - 16, TOUCH,
                                  true, ui, select_option, i);
        lv_obj_add_event_cb(option, picker_key, LV_EVENT_KEY, ui);
        const char *name = option_name(ui, ui->picker, i);
        text_at(option, 11, 0, w - 60, TOUCH - 2, name,
                ui->font, selected ? MONITOR_MUTED : MONITOR_TEXT, LV_TEXT_ALIGN_LEFT, true);
        if (selected) {
            text_at(option, w - 46, 0, 18, TOUCH - 2, "✓", ui->font, MONITOR_CYAN, LV_TEXT_ALIGN_CENTER, false);
            selected_option = option;
        }
        if (!first_option) first_option = option;
        ++row;
    }
    if (total_pages > 1) {
        uint32_t children = lv_obj_get_child_count(popup);
        pager(ui, popup, (w - 170) / 2, 7 + (int)visible * (TOUCH + GAP),
              ui->picker_page, total_pages, change_picker_page);
        lv_obj_add_event_cb(lv_obj_get_child(popup, children), picker_key, LV_EVENT_KEY, ui);
        lv_obj_add_event_cb(lv_obj_get_child(popup, children + 1), picker_key, LV_EVENT_KEY, ui);
    }
    if (lv_group_get_default()) lv_group_focus_obj(selected_option ? selected_option : first_option);
}

static void open_picker(lv_event_t *event)
{
    MonitorUi *ui = lv_event_get_user_data(event);
    ui->picker = (MonitorSelection)clicked_index(event);
    size_t position = 0;
    size_t limit = option_capacity(ui, ui->picker);
    for (size_t i = 0; i < limit; ++i) {
        if (!shown_option(ui, i)) continue;
        if (same(option_id(ui, ui->picker, i), ui->selection[ui->picker])) {
            ui->picker_page = position / PAGE_SIZE;
            render_picker(ui);
            return;
        }
        ++position;
    }
    ui->picker_page = 0;
    render_picker(ui);
}

static void render_body(MonitorUi *ui)
{
    lv_obj_clean(ui->body);
    ui->overlay = NULL;
    ui->picker_anchor = NULL;
    switch (ui->page) {
        case MONITOR_OVERVIEW: render_overview(ui); break;
        case MONITOR_COOLING: render_cooling(ui); break;
        case MONITOR_NETWORK: render_network(ui); break;
    }
}

static void redraw(MonitorUi *ui)
{
    if (!ui->standby) {
        lv_obj_clean(ui->header);
        render_header(ui);
    }
    render_body(ui);
}

static void root_deleted(lv_event_t *event)
{
    MonitorUi *ui = lv_event_get_user_data(event);
    for (size_t i = 0; i < sizeof(ui->selection) / sizeof(*ui->selection); ++i) lv_free(ui->selection[i]);
    lv_free(ui->nic_name);
    lv_free(ui);
}

static MonitorUi *create(lv_obj_t *screen, MonitorSelectionChanged on_selection, void *context,
                         bool standby, bool chinese, const lv_font_t *text, const MonitorSnapshot *initial)
{
    lv_obj_update_layout(screen);
    int width = lv_obj_get_width(screen);
    int height = lv_obj_get_height(screen);
    bool large = width == 1024 && height == 600;
    if (!large && !(width == 800 && height == 480)) return NULL;

    MonitorUi *ui = lv_malloc_zeroed(sizeof(*ui));
    if (!ui) return NULL;
    ui->width = width;
    ui->height = height;
    ui->large = large;
    ui->standby = standby;
    ui->chinese = chinese;
    ui->font = text ? text : lv_font_get_default();
    ui->inset = large ? 16 : 12;
    ui->body_width = width - 2 * ui->inset;
    ui->on_selection = on_selection;
    ui->context = context;
    ui->snapshot.cpu = absent_metric;
    ui->snapshot.memory = absent_metric;
    ui->root = box(screen, 0, 0, width, height, MONITOR_SCREEN);
    lv_obj_add_event_cb(ui->root, root_deleted, LV_EVENT_DELETE, ui);
    if (standby) {
        ui->body = box(ui->root, 0, 0, width, height, 0);
    } else {
        ui->header = box(ui->root, 0, 0, width, HEADER_H, 0);
        ui->body = box(ui->root, 0, HEADER_H, width, height - HEADER_H - NAV_H, 0);
        ui->nav = box(ui->root, 0, height - NAV_H, width, NAV_H, MONITOR_PANEL);
        render_nav(ui);
    }
    if (initial) monitor_ui_set_snapshot(ui, initial);
    else redraw(ui);
    return ui;
}

MonitorUi *monitor_ui_create(lv_obj_t *screen, MonitorSelectionChanged on_selection, void *context)
{
    return create(screen, on_selection, context, false, monitor_chinese, s_default_font, NULL);
}

MonitorUi *monitor_ui_create_with_snapshot(lv_obj_t *screen, const MonitorSnapshot *snapshot)
{
    return create(screen, NULL, NULL, false, monitor_chinese, s_default_font, snapshot);
}

MonitorUi *monitor_ui_create_standby(lv_obj_t *screen, bool chinese, const lv_font_t *text)
{
    return create(screen, NULL, NULL, true, chinese, text, NULL);
}

void monitor_ui_destroy(MonitorUi *ui)
{
    lv_obj_delete(ui->root);
}

void monitor_ui_set_snapshot(MonitorUi *ui, const MonitorSnapshot *snapshot)
{
    bool picker_was_open = ui->overlay != NULL;
    ui->snapshot = *snapshot;
    reconcile_selection(ui, MONITOR_SELECT_GPU);
    reconcile_selection(ui, MONITOR_SELECT_DEVICE);
    reconcile_selection(ui, MONITOR_SELECT_INTERFACE);
    redraw(ui);
    if (picker_was_open) render_picker(ui);
}

void monitor_ui_show(MonitorUi *ui, MonitorPage page)
{
    if (ui->standby || page < MONITOR_OVERVIEW || page > MONITOR_NETWORK) return;
    if (ui->page == page) {
        monitor_ui_dismiss_picker(ui);
        return;
    }
    ui->page = page;
    lv_obj_clean(ui->nav);
    render_nav(ui);
    render_body(ui);
}

bool monitor_ui_select(MonitorUi *ui, MonitorSelection kind, const char *id)
{
    size_t index = find_option(ui, kind, id);
    if (index >= option_capacity(ui, kind)) return false;
    choose_option(ui, kind, index, false, false);
    return true;
}
