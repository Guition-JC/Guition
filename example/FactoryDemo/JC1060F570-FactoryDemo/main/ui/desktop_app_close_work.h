#pragma once

#include <stdatomic.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

typedef struct {
    void (*run)(void *context);
    void *context;
    atomic_bool finished;
    bool started;
} desktop_app_close_work_t;

static inline void desktop_app_close_worker(void *context)
{
    desktop_app_close_work_t *work = context;
    work->run(work->context);
    atomic_store_explicit(&work->finished, true, memory_order_release);
    vTaskDelete(NULL);
}

/** Start or poll a backend shutdown job. The job may not access LVGL. */
static inline bool desktop_app_close_work_poll(desktop_app_close_work_t *work,
                                               void (*run)(void *context),
                                               void *context)
{
    if (!work->started) {
        work->run = run;
        work->context = context;
        atomic_store_explicit(&work->finished, false, memory_order_relaxed);
        work->started = xTaskCreate(desktop_app_close_worker, "app_close", 5120,
                                   work, tskIDLE_PRIORITY + 2, NULL) == pdPASS;
        return false;
    }
    if (!atomic_load_explicit(&work->finished, memory_order_acquire)) {
        return false;
    }
    work->started = false;
    return true;
}
