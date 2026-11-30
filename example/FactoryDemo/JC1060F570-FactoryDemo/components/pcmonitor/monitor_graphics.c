#include "monitor_graphics.h"

#include "monitor_theme.h"

#include <math.h>

#define DIAL_CENTER 82
#define DIAL_START_DEG 135
#define DIAL_SWEEP_DEG 270
#define DIAL_SWEEP_RAD (4.71238898038469)
#define DIAL_START_RAD (2.356194490192345)
#define DIAL_TRACK_RADIUS 68
#define DIAL_TRACK_WIDTH 8

#define HISTORY_MS 60000
#define DASH_LENGTH 12

typedef struct {
    MonitorSeries series;
    double minimum;
    double maximum;
    double divisor;
    lv_color_t color;
    bool dashed;
} PlotDrawing;

static void line(lv_layer_t *layer, lv_draw_line_dsc_t *style,
                 lv_point_precise_t from, lv_point_precise_t to)
{
    style->p1 = from;
    style->p2 = to;
    lv_draw_line(layer, style);
}

static void polyline(lv_layer_t *layer, lv_draw_line_dsc_t *style,
                     const lv_point_precise_t *points, size_t count)
{
    for(size_t i = 1; i < count; ++i) {
        line(layer, style, points[i - 1], points[i]);
    }
}

static void triangle(lv_layer_t *layer, lv_color_t color, lv_point_precise_t first,
                     lv_point_precise_t second, lv_point_precise_t third)
{
    lv_draw_triangle_dsc_t style;
    lv_draw_triangle_dsc_init(&style);
    style.color = color;
    style.p[0] = first;
    style.p[1] = second;
    style.p[2] = third;
    lv_draw_triangle(layer, &style);
}

static lv_area_t object_area(lv_event_t *event)
{
    lv_area_t area;
    lv_obj_get_coords(lv_event_get_current_target_obj(event), &area);
    return area;
}

static void bezel_outline(lv_layer_t *layer, lv_draw_line_dsc_t *stroke,
                          lv_area_t area, int32_t corner)
{
    const lv_point_precise_t outline[] = {
        {area.x1 + corner, area.y1}, {area.x2 - corner, area.y1},
        {area.x2, area.y1 + corner}, {area.x2, area.y2 - corner},
        {area.x2 - corner, area.y2}, {area.x1 + corner, area.y2},
        {area.x1, area.y2 - corner}, {area.x1, area.y1 + corner},
        {area.x1 + corner, area.y1},
    };
    polyline(layer, stroke, outline, sizeof(outline) / sizeof(outline[0]));
}

static void bezel_event(lv_event_t *event)
{
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_area_t area = object_area(event);
    int32_t left = area.x1;
    int32_t top = area.y1;
    int32_t right = area.x2;
    int32_t bottom = area.y2;
    const int32_t cut = 12;

    lv_draw_rect_dsc_t fill;
    lv_draw_rect_dsc_init(&fill);
    fill.bg_color = lv_color_hex(MONITOR_PANEL);
    const lv_area_t middle = {left, top + cut, right, bottom - cut};
    const lv_area_t vertical = {left + cut, top, right - cut, bottom};
    lv_draw_rect(layer, &fill, &middle);
    lv_draw_rect(layer, &fill, &vertical);
    triangle(layer, fill.bg_color, (lv_point_precise_t){left, top + cut},
             (lv_point_precise_t){left + cut, top}, (lv_point_precise_t){left + cut, top + cut});
    triangle(layer, fill.bg_color, (lv_point_precise_t){right - cut, top},
             (lv_point_precise_t){right, top + cut}, (lv_point_precise_t){right - cut, top + cut});
    triangle(layer, fill.bg_color, (lv_point_precise_t){left, bottom - cut},
             (lv_point_precise_t){left + cut, bottom}, (lv_point_precise_t){left + cut, bottom - cut});
    triangle(layer, fill.bg_color, (lv_point_precise_t){right - cut, bottom},
             (lv_point_precise_t){right, bottom - cut}, (lv_point_precise_t){right - cut, bottom - cut});

    lv_draw_line_dsc_t stroke;
    lv_draw_line_dsc_init(&stroke);
    stroke.color = lv_color_hex(MONITOR_BORDER);
    bezel_outline(layer, &stroke, area, cut);

    lv_area_t inner = {left + 4, top + 4, right - 4, bottom - 4};
    stroke.color = lv_color_hex(MONITOR_GRID);
    bezel_outline(layer, &stroke, inner, cut - 4);

    stroke.color = lv_color_hex(MONITOR_CYAN);
    const lv_point_precise_t start[] = {{inner.x1, top + 24},
        {inner.x1, top + 12}, {left + 12, inner.y1}};
    const lv_point_precise_t end[] = {{right - 12, inner.y2},
        {inner.x2, bottom - 12}, {inner.x2, bottom - 24}};
    polyline(layer, &stroke, start, sizeof(start) / sizeof(start[0]));
    polyline(layer, &stroke, end, sizeof(end) / sizeof(end[0]));
}

static double dial_radians(double percent)
{
    return DIAL_START_RAD + DIAL_SWEEP_RAD * percent / 100.0;
}

static lv_point_precise_t dial_point(lv_point_t center, double radius, double radians)
{
    return (lv_point_precise_t){
        center.x + lround(radius * cos(radians)),
        center.y + lround(radius * sin(radians)),
    };
}

static void dial_grid(lv_layer_t *layer, lv_point_t center)
{
    lv_draw_line_dsc_t stroke;
    lv_draw_line_dsc_init(&stroke);
    stroke.color = lv_color_hex(MONITOR_GRID);

    const int32_t radius = 57;
    for(int32_t offset = -48; offset <= 48; offset += 12) {
        int32_t reach = (int32_t)sqrt(radius * radius - offset * offset);
        line(layer, &stroke, (lv_point_precise_t){center.x + offset, center.y - reach},
             (lv_point_precise_t){center.x + offset, center.y + reach});
        line(layer, &stroke, (lv_point_precise_t){center.x - reach, center.y + offset},
             (lv_point_precise_t){center.x + reach, center.y + offset});
    }
}

static void dial_ticks(lv_layer_t *layer, lv_point_t center)
{
    lv_draw_line_dsc_t stroke;
    lv_draw_line_dsc_init(&stroke);
    for(int32_t index = 0; index <= 40; ++index) {
        bool major = index % 4 == 0;
        double radians = dial_radians(index * 2.5);
        stroke.color = lv_color_hex(major ? MONITOR_CYAN : MONITOR_BORDER);
        stroke.opa = LV_OPA_80;
        line(layer, &stroke, dial_point(center, major ? 71 : 73, radians),
             dial_point(center, 77, radians));
    }
}

static void arc(lv_layer_t *layer, lv_point_t center, uint16_t radius,
                int32_t width, lv_color_t color, lv_opa_t opacity,
                double first_percent, double last_percent)
{
    lv_draw_arc_dsc_t style;
    lv_draw_arc_dsc_init(&style);
    style.center = center;
    style.radius = radius;
    style.width = width;
    style.color = color;
    style.opa = opacity;
    style.start_angle = DIAL_START_DEG + DIAL_SWEEP_DEG * first_percent / 100.0;
    style.end_angle = DIAL_START_DEG + DIAL_SWEEP_DEG * last_percent / 100.0;
    lv_draw_arc(layer, &style);
}

static void dial_progress(lv_layer_t *layer, lv_point_t center, double value)
{
    static const struct {
        int32_t start;
        int32_t end;
        uint32_t from;
        uint32_t to;
    } spans[] = {
        {0, 56, MONITOR_GAUGE_LOW, MONITOR_GAUGE_LOW},
        {56, 64, MONITOR_GAUGE_LOW, MONITOR_GAUGE_MID},
        {64, 76, MONITOR_GAUGE_MID, MONITOR_GAUGE_MID},
        {76, 84, MONITOR_GAUGE_MID, MONITOR_GAUGE_HIGH},
        {84, 100, MONITOR_GAUGE_HIGH, MONITOR_GAUGE_HIGH},
    };

    for(size_t i = 0; i < sizeof(spans) / sizeof(spans[0]); ++i) {
        if(value <= spans[i].start) break;

        double end = fmin(value, spans[i].end);
        lv_color_t from = lv_color_hex(spans[i].from);
        lv_color_t to = lv_color_hex(spans[i].to);
        if(spans[i].from == spans[i].to) {
            arc(layer, center, DIAL_TRACK_RADIUS, DIAL_TRACK_WIDTH, from,
                LV_OPA_COVER, fmax(0, spans[i].start - 0.5), end);
            continue;
        }

        for(int32_t start = spans[i].start; start < end; ++start) {
            double step_end = fmin(end, start + 1);
            double midpoint = (start + step_end) / 2.0;
            uint8_t blend = lround(255.0 * (midpoint - spans[i].start) /
                                   (spans[i].end - spans[i].start));
            /* A small overlap covers antialiasing seams between adjacent arcs. */
            arc(layer, center, DIAL_TRACK_RADIUS, DIAL_TRACK_WIDTH,
                lv_color_mix(to, from, blend), LV_OPA_COVER, start - 0.5, step_end);
        }
    }

    double radians = dial_radians(value);
    lv_point_precise_t tip = dial_point(center, 58, radians);
    lv_point_precise_t base = dial_point(center, 50, radians);
    int32_t dx = lround(4.5 * sin(radians));
    int32_t dy = lround(4.5 * cos(radians));
    triangle(layer, lv_color_hex(MONITOR_TEXT), tip,
             (lv_point_precise_t){base.x + dx, base.y - dy},
             (lv_point_precise_t){base.x - dx, base.y + dy});
}

static void dial_event(lv_event_t *event)
{
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_area_t area = object_area(event);
    lv_point_t center = {area.x1 + DIAL_CENTER, area.y1 + DIAL_CENTER};
    const double *value = lv_event_get_user_data(event);

    dial_grid(layer, center);
    arc(layer, center, 80, 1, lv_color_hex(MONITOR_BORDER), LV_OPA_COVER, 0, 100);
    arc(layer, center, 57, 1, lv_color_hex(MONITOR_CYAN), 166, 0, 100);
    dial_ticks(layer, center);
    arc(layer, center, DIAL_TRACK_RADIUS, DIAL_TRACK_WIDTH, lv_color_hex(MONITOR_SCREEN),
        LV_OPA_50, 0, 100);
    if(value && isfinite(*value) && *value > 0) {
        dial_progress(layer, center, fmin(*value, 100));
    }
}

static void plot_grid(lv_layer_t *layer, lv_area_t area)
{
    lv_draw_line_dsc_t stroke;
    lv_draw_line_dsc_init(&stroke);
    stroke.color = lv_color_hex(MONITOR_GRID);
    for(int32_t i = 0; i < 5; ++i) {
        int32_t x = area.x1 + i * (area.x2 - area.x1) / 4;
        line(layer, &stroke, (lv_point_precise_t){x, area.y1}, (lv_point_precise_t){x, area.y2});
    }
    for(int32_t i = 0; i < 3; ++i) {
        int32_t y = area.y1 + i * (area.y2 - area.y1) / 2;
        line(layer, &stroke, (lv_point_precise_t){area.x1, y}, (lv_point_precise_t){area.x2, y});
    }
}

static lv_point_precise_t plot_point(const PlotDrawing *drawing, lv_area_t area,
                                    const MonitorPoint *sample)
{
    double value = (sample->value / drawing->divisor - drawing->minimum) /
                   (drawing->maximum - drawing->minimum);
    value = fmax(0, fmin(value, 1));
    return (lv_point_precise_t){
        area.x2 - lround((sample->age_ms / (double)HISTORY_MS) * (area.x2 - area.x1)),
        area.y2 - lround(value * (area.y2 - area.y1)),
    };
}

static void plot_dot(lv_layer_t *layer, lv_color_t color, lv_point_precise_t point)
{
    lv_draw_rect_dsc_t dot;
    lv_draw_rect_dsc_init(&dot);
    dot.bg_color = color;
    dot.radius = LV_RADIUS_CIRCLE;
    const lv_area_t area = {point.x - 1, point.y - 1, point.x + 1, point.y + 1};
    lv_draw_rect(layer, &dot, &area);
}

static void dashed_segment(lv_layer_t *layer, lv_draw_line_dsc_t *stroke,
                          lv_point_precise_t from, lv_point_precise_t to, double *phase)
{
    double dx = to.x - from.x;
    double dy = to.y - from.y;
    double length = hypot(dx, dy);
    for(double position = -*phase; position < length; position += DASH_LENGTH * 2) {
        double start = fmax(0, position);
        double end = fmin(length, position + DASH_LENGTH);
        if(end <= start) continue;

        lv_point_precise_t first = {from.x + lround(dx * start / length),
                                    from.y + lround(dy * start / length)};
        lv_point_precise_t last = {from.x + lround(dx * end / length),
                                   from.y + lround(dy * end / length)};
        line(layer, stroke, first, last);
    }
    *phase = fmod(*phase + length, DASH_LENGTH * 2);
}

static void plot_event(lv_event_t *event)
{
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_area_t area = object_area(event);
    const PlotDrawing *drawing = lv_event_get_user_data(event);
    plot_grid(layer, area);

    if(!drawing || !drawing->series.points) return;

    lv_draw_line_dsc_t stroke;
    lv_draw_line_dsc_init(&stroke);
    stroke.width = 2;
    stroke.color = drawing->color;

    lv_point_precise_t previous = {0, 0};
    size_t run = 0;
    double phase = 0;
    for(size_t i = 0; i < drawing->series.count; ++i) {
        const MonitorPoint *sample = &drawing->series.points[i];
        if(sample->age_ms > HISTORY_MS || !isfinite(sample->value)) {
            if(run == 1) plot_dot(layer, stroke.color, previous);
            run = 0;
            phase = 0;
            continue;
        }

        lv_point_precise_t current = plot_point(drawing, area, sample);
        if(run && drawing->dashed) {
            dashed_segment(layer, &stroke, previous, current, &phase);
        } else if(run) {
            line(layer, &stroke, previous, current);
        }
        previous = current;
        ++run;
    }
    if(run == 1) plot_dot(layer, stroke.color, previous);
}

static void free_drawing(lv_event_t *event)
{
    lv_free(lv_event_get_user_data(event));
}

void monitor_draw_bezel(lv_obj_t *obj)
{
    lv_obj_add_event_cb(obj, bezel_event, LV_EVENT_DRAW_MAIN, NULL);
}

void monitor_draw_dial(lv_obj_t *obj, double value)
{
    double *drawing = lv_malloc(sizeof(*drawing));
    if(drawing) {
        *drawing = value;
        lv_obj_add_event_cb(obj, free_drawing, LV_EVENT_DELETE, drawing);
    }
    lv_obj_add_event_cb(obj, dial_event, LV_EVENT_DRAW_MAIN, drawing);
}

void monitor_draw_plot(lv_obj_t *obj, const MonitorSeries *series,
                       double minimum, double maximum, double divisor,
                       uint32_t color, bool dashed)
{
    PlotDrawing *drawing = NULL;
    if(series && divisor > 0 && maximum > minimum) {
        drawing = lv_malloc(sizeof(*drawing));
        if(drawing) {
            *drawing = (PlotDrawing){*series, minimum, maximum, divisor, lv_color_hex(color), dashed};
            lv_obj_add_event_cb(obj, free_drawing, LV_EVENT_DELETE, drawing);
        }
    }
    lv_obj_add_event_cb(obj, plot_event, LV_EVENT_DRAW_MAIN, drawing);
}
