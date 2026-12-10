#pragma once
#include <stddef.h>
static inline int xTaskCreate(void (*fn)(void *), const char *name, unsigned stack,
                             void *arg, unsigned priority, void *task)
{
    (void)fn; (void)name; (void)stack; (void)arg; (void)priority; (void)task;
    return pdPASS;
}
