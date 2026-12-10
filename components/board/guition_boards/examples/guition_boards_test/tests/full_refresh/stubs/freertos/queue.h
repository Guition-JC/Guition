#pragma once
#include <stddef.h>
typedef void *QueueHandle_t;
static inline QueueHandle_t xQueueCreate(unsigned length, unsigned size)
{
    (void)length; (void)size;
    return (void *)1;
}
static inline int xQueueReceive(QueueHandle_t queue, void *data, unsigned wait)
{
    (void)queue; (void)data; (void)wait;
    return 0;
}
static inline int xQueueSend(QueueHandle_t queue, const void *data, unsigned wait)
{
    (void)queue; (void)data; (void)wait;
    return pdPASS;
}
