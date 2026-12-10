#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define TEST_POINT_LIMIT 200
#define TEST_DIRECTORY_LIMIT 5
#define TEST_NAME_SIZE 256
typedef struct {
    int x, y;
} test_model_point_t;
typedef struct {
    test_model_point_t points[TEST_POINT_LIMIT];
    size_t next, count;
} test_point_history_t;
void test_history_add(test_point_history_t *history, int x, int y);
void test_directory_insert(char names[TEST_DIRECTORY_LIMIT][TEST_NAME_SIZE], size_t *count, const char *name);
