/* Real driver decoding + application callback/lifecycle. GPIO, time and Board
 * Manager ownership are simulated; hardware wiring is not validated here. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../main/test_accessories.c"
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include "../../managed_components/espressif__knob/iot_knob.c"
#pragma GCC diagnostic pop

struct test_timer { esp_timer_create_args_t args; uint64_t deadline, period; bool active, deleted; };
static struct test_timer timers[128];
static unsigned timer_count;
static uint64_t time_us;
static bool timer_context;
static unsigned semaphore_tokens;
static int refs;
static uint8_t levels[64];
#if CONFIG_ESP_BOARD_JC3636K518
static const uint8_t pin_a = 8, pin_b = 7;
#elif CONFIG_ESP_BOARD_JC3636F118
static const uint8_t pin_a = 7, pin_b = 6;
#elif CONFIG_ESP_BOARD_JC3636F318
static const uint8_t pin_a = 3, pin_b = 2;
#else
static const uint8_t pin_a = 2, pin_b = 1;
#endif
static dev_knob_handles_t native;
static uint8_t direction_config;
static dev_knob_config_t native_config;
static bool fail_sampler_create, fail_sampler_start, fail_sampler_stop, fail_config;
static void advance(uint64_t delta)
{
    uint64_t end = time_us + delta;
    for (;;) {
        struct test_timer *next = NULL;
        for (unsigned i = 0; i < timer_count; ++i)
            if (timers[i].active && !timers[i].deleted && timers[i].deadline <= end &&
                (!next || timers[i].deadline < next->deadline)) next = &timers[i];
        if (!next) break;
        time_us = next->deadline;
        next->active = next->period != 0;
        next->deadline += next->period;
        assert(!timer_context);
        timer_context = true;
        next->args.callback(next->args.arg);
        timer_context = false;
    }
    time_us = end;
}
SemaphoreHandle_t xSemaphoreCreateBinary(void) { return &semaphore_tokens; }
void vSemaphoreDelete(SemaphoreHandle_t sem) { assert(sem == &semaphore_tokens); }
int xSemaphoreGive(SemaphoreHandle_t sem)
{ assert(sem == &semaphore_tokens && timer_context); ++semaphore_tokens; return 1; }
int xSemaphoreTake(SemaphoreHandle_t sem, unsigned timeout)
{
    assert(sem == &semaphore_tokens && timeout == portMAX_DELAY);
    assert(!timer_context && "Blocking the timer dispatcher would deadlock lifecycle");
    advance(1);
    assert(semaphore_tokens == 1 && "Lifecycle did not complete");
    --semaphore_tokens;
    return 1;
}
esp_err_t esp_timer_create(const esp_timer_create_args_t *args, esp_timer_handle_t *out)
{ if (fail_sampler_create && !strcmp(args->name, "test_knob_pulse")) return ESP_FAIL; assert(timer_count < 128 && args->dispatch_method == ESP_TIMER_TASK); *out = &timers[timer_count++]; (*out)->args = *args; return ESP_OK; }
esp_err_t esp_timer_start_once(esp_timer_handle_t t, uint64_t delay)
{ assert(!t->active && !t->deleted); t->deadline = time_us + delay; t->period = 0; t->active = true; return ESP_OK; }
esp_err_t esp_timer_start_periodic(esp_timer_handle_t t, uint64_t period)
{ if (fail_sampler_start && !strcmp(t->args.name, "test_knob_pulse")) return ESP_FAIL; assert(!t->active && !t->deleted && period); t->deadline = time_us + period; t->period = period; t->active = true; return ESP_OK; }
esp_err_t esp_timer_stop(esp_timer_handle_t t) { if (fail_sampler_stop && !strcmp(t->args.name, "test_knob_pulse")) return ESP_FAIL; assert(!t->deleted); t->active = false; return ESP_OK; }
esp_err_t esp_timer_delete(esp_timer_handle_t t) { assert(!t->active); t->deleted = true; return ESP_OK; }
static esp_err_t gpio_init(uint32_t pin) { assert(pin < 64); return ESP_OK; }
int gpio_get_level(gpio_num_t pin) { assert(timer_context && refs == 1); return levels[pin]; }
static uint8_t gpio_read(void *pin) { return levels[(uintptr_t)pin]; }
const knob_hal_t knob_gpio_hal = { .init = gpio_init, .deinit = gpio_init, .get_key_level = gpio_read };
bool esp_board_manager_check_name(const char *name) { return !strcmp(name, "knob"); }
esp_err_t esp_board_manager_init_device_by_name(const char *name)
{
    assert(timer_context && !strcmp(name, "knob") && refs == 0);
    native_config = (dev_knob_config_t){.name = "knob", .sub_type = "gpio",
        .knob_config = {.gpio_encoder_a = pin_a, .gpio_encoder_b = pin_b, .default_direction = direction_config}};
    native.knob_handle = iot_knob_create(&native_config.knob_config);
    assert(native.knob_handle); ++refs; return ESP_OK;
}
esp_err_t esp_board_manager_get_device_handle(const char *name, void **out)
{ assert(timer_context && !strcmp(name, "knob") && refs == 1); *out = &native; return ESP_OK; }
esp_err_t esp_board_manager_deinit_device_by_name(const char *name)
{ assert(timer_context && !strcmp(name, "knob") && refs == 1); assert(iot_knob_delete(native.knob_handle) == ESP_OK); native.knob_handle = NULL; --refs; return ESP_OK; }
esp_err_t esp_board_manager_get_device_config(const char *name, void **out)
{ assert(timer_context && !strcmp(name, "knob") && refs == 1); if (fail_config) return ESP_FAIL; *out = &native_config; return ESP_OK; }
static unsigned phase_us = 12000;
static void pins(int a, int b)
{ levels[pin_a] = a; levels[pin_b] = b; advance(phase_us); }
static void cycle(bool forward)
{
    if (forward) { pins(0, 1); pins(0, 0); pins(1, 0); pins(1, 1); }
    else { pins(1, 0); pins(0, 0); pins(0, 1); pins(1, 1); }
}
int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "--directional-pulses")) {
        levels[pin_b] = levels[pin_a] = 1;
#if TEST_KNOB_DIRECTIONAL_PULSES
        fail_sampler_create = true;
        assert(test_knob_start() == ESP_FAIL && refs == 0);
        fail_sampler_create = false;
        fail_sampler_start = true;
        assert(test_knob_start() == ESP_FAIL && refs == 0);
        fail_sampler_start = false;
        fail_config = true;
        assert(test_knob_start() == ESP_FAIL && refs == 0);
        fail_config = false;
#endif
        for (int repetition = 0; repetition < 20; ++repetition) {
            direction_config = repetition & 1;
            int a_sign = direction_config ? 1 : -1;
            levels[pin_b] = levels[pin_a] = 1;
            assert(test_knob_start() == ESP_OK);
            pins(1, 1);
            pins(0, 1); pins(1, 1);
            int count, direction;
            test_knob_read(&count, &direction);
            if (count != a_sign || direction != a_sign) {
                printf("A pulse (GPIO %u/%u): count=%d direction=%d; expected %d/%d\n", pin_a, pin_b, count, direction, a_sign, a_sign);
                fflush(stdout);
            }
            assert(count == a_sign && direction == a_sign);
            pins(1, 0); pins(1, 1);
            test_knob_read(&count, &direction);
            assert(count == 0 && direction == -a_sign);
            /* One sampled low is bounce. A held-low contact emits only on release. */
            levels[pin_a] = 0; advance(3000); levels[pin_a] = 1; advance(6000);
            test_knob_read(&count, &direction); assert(count == 0);
            levels[pin_a] = 0; advance(1000000);
            test_knob_read(&count, &direction); assert(count == 0);
            pins(1, 1);
            test_knob_read(&count, &direction); assert(count == a_sign);
#if TEST_KNOB_DIRECTIONAL_PULSES
            fail_sampler_stop = true;
            assert(test_knob_stop() == ESP_FAIL && refs == 1);
            advance(12000);
            fail_sampler_stop = false;
#endif
            assert(test_knob_stop() == ESP_OK && refs == 0);
            advance(12000);
        }
        printf("Directional contacts (GPIO %u/%u): A -1/B +1, bounce, held contact, inverted direction, timer errors and 20 reentries PASS\n", pin_a, pin_b);
        return 0;
    }
    assert(argc == 1);
    for (int iteration = 0; iteration < 20; ++iteration) {
        direction_config = iteration & 1;
        levels[pin_b] = levels[pin_a] = 1;
        assert(test_knob_start() == ESP_OK);
        pins(1, 1);
        int count, direction;
        test_knob_read(&count, &direction); assert(count == 0 && direction == 0);
        cycle(true); cycle(true);
        test_knob_read(&count, &direction);
        int sign = direction_config ? -1 : 1;
        assert(count == sign * 4 && direction == sign);
        cycle(false);
        test_knob_read(&count, &direction); assert(count == sign * 2 && direction == -sign);
        assert(test_knob_stop() == ESP_OK && refs == 0);
        advance(20000);
    }
    direction_config = 0;
    for (unsigned gap = 0; gap <= 1; ++gap) {
    printf("Inter-cycle idle gap: %u ms\n", gap * 20);
    puts("Phase duration (ms): min/max count across 0/1/2 ms sampling offsets; expected 40");
    for (unsigned duration = 1; duration <= 12; ++duration) {
        int minimum = 1000, maximum = -1000;
        for (unsigned offset = 0; offset < 3; ++offset) {
            levels[pin_b] = levels[pin_a] = 1;
            assert(test_knob_start() == ESP_OK);
            advance(12000 + offset * 1000);
            phase_us = duration * 1000;
            for (int cycle_index = 0; cycle_index < 20; ++cycle_index) { cycle(true); advance(gap * 20000); }
            advance(12000);
            int count, direction;
            test_knob_read(&count, &direction);
            if (count < minimum) minimum = count;
            if (count > maximum) maximum = count;
            if (duration >= 6) assert(count == 40 && direction == 1);
            assert(test_knob_stop() == ESP_OK);
        }
        printf("%2u: %d/%d\n", duration, minimum, maximum);
    }
    }
    puts("Real KNOB driver: quadrature -> application count/direction, native wrap, timer lifecycle and 20 reentries PASS");
}
