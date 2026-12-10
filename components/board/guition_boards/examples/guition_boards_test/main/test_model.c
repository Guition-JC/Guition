#include "test_model.h"
#include <stdio.h>
#include <string.h>
void test_history_add(test_point_history_t *h, int x, int y)
{
    h->points[h->next] = (test_model_point_t){x, y};
    h->next = (h->next + 1) % TEST_POINT_LIMIT;
    if (h->count < TEST_POINT_LIMIT)
        ++h->count;
}
void test_directory_insert(char names[TEST_DIRECTORY_LIMIT][TEST_NAME_SIZE], size_t *count, const char *name)
{
    size_t pos = 0;
    while (pos < *count && strcmp(names[pos], name) < 0)
        ++pos;
    if (pos == TEST_DIRECTORY_LIMIT)
        return;
    size_t end = *count < TEST_DIRECTORY_LIMIT ? (*count)++ : TEST_DIRECTORY_LIMIT - 1;
    for (size_t i = end; i > pos; --i)
        memcpy(names[i], names[i - 1], TEST_NAME_SIZE);
    snprintf(names[pos], TEST_NAME_SIZE, "%s", name);
}
