#include <assert.h>
#include "../main/test_storage.c"

int main(void)
{
    char names[TEST_DIRECTORY_LIMIT][TEST_NAME_SIZE];
    char detail[128];
    size_t count = 99;
    memset(names, 'x', sizeof(names));
    assert(test_storage_sd(names, &count, NULL, detail, sizeof(detail)) == ESP_ERR_NOT_SUPPORTED);
    assert(count == 0 && names[0][0] == '\0');
    assert(strstr(detail, "not enabled"));
    puts("Disabled SD: no device references, empty result and not-supported status PASS");
}
