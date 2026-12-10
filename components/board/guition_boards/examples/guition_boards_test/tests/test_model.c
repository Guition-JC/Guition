#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "test_model.h"

static void history_keeps_latest_points(void)
{
    test_point_history_t history = {0};
    for (int i = 0; i < TEST_POINT_LIMIT; ++i) {
        test_history_add(&history, i, -i);
        assert(history.count == (size_t)i + 1);
    }
    assert(history.next == 0);
    test_history_add(&history, 200, -200);
    assert(history.count == TEST_POINT_LIMIT);
    assert(history.next == 1);
    assert(history.points[0].x == 200);
    assert(history.points[1].x == 1);

    /* Multiple wraps must preserve chronological order from the oldest slot. */
    for (int i = 201; i < 1003; ++i) test_history_add(&history, i, -i);
    for (size_t i = 0; i < history.count; ++i) {
        size_t slot = (history.next + i) % TEST_POINT_LIMIT;
        assert(history.points[slot].x == 803 + (int)i);
        assert(history.points[slot].y == -803 - (int)i);
    }
    memset(&history, 0, sizeof(history));
    test_history_add(&history, 12, 34);
    assert(history.count == 1 && history.next == 1);
    assert(history.points[0].x == 12 && history.points[0].y == 34);
}

static int compare_names(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static void directory_matches_sorted_prefix(void)
{
    const char *input[] = {"zeta", "Zebra", "omega", "beta", "alpha", "02", "01", "folder", "中文目录"};
    const size_t length = sizeof(input) / sizeof(input[0]);
    /* Exercise every first item and both traversal directions. */
    for (size_t start = 0; start < length; ++start) {
        for (int direction = -1; direction <= 1; direction += 2) {
            char actual[TEST_DIRECTORY_LIMIT][TEST_NAME_SIZE] = {{0}};
            const char *seen[sizeof(input) / sizeof(input[0])];
            size_t count = 0;
            for (size_t i = 0; i < length; ++i) {
                size_t index = direction > 0 ? (start + i) % length : (start + length - i) % length;
                seen[i] = input[index];
                test_directory_insert(actual, &count, input[index]);
                const char *expected[sizeof(input) / sizeof(input[0])];
                memcpy(expected, seen, (i + 1) * sizeof(*seen));
                qsort(expected, i + 1, sizeof(*expected), compare_names);
                size_t expected_count = i + 1 < TEST_DIRECTORY_LIMIT ? i + 1 : TEST_DIRECTORY_LIMIT;
                assert(count == expected_count);
                for (size_t j = 0; j < count; ++j) assert(strcmp(actual[j], expected[j]) == 0);
            }
        }
    }
}

static void directory_preserves_maximum_name(void)
{
    char names[TEST_DIRECTORY_LIMIT][TEST_NAME_SIZE] = {{0}};
    size_t count = 0;
    char longest[TEST_NAME_SIZE];
    memset(longest, 'a', sizeof(longest) - 1);
    longest[sizeof(longest) - 1] = '\0';
    test_directory_insert(names, &count, "z");
    test_directory_insert(names, &count, longest);
    assert(count == 2);
    assert(strcmp(names[0], longest) == 0);
    assert(strcmp(names[1], "z") == 0);
}

int main(void)
{
    history_keeps_latest_points();
    directory_matches_sorted_prefix();
    directory_preserves_maximum_name();
    puts("Model tests passed: 200-point history and five-directory sorted prefix");
    return 0;
}
