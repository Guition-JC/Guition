#include <assert.h>
#include <dirent.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdatomic.h>
#include "backend_stubs.h"
static DIR *fake_opendir(const char *path);
static struct dirent *fake_readdir(DIR *d);
static int fake_closedir(DIR *d);
static int fake_stat(const char *p, struct stat *s);
#define opendir fake_opendir
#define readdir fake_readdir
#define closedir fake_closedir
#define stat(p, s) fake_stat(p, s)
#include "../main/test_storage.c"
static TaskHandle_t task = (void *)1;
static char forwarded[2048];
static size_t used;
static int sink(const char *f, va_list a)
{
    int n = vsnprintf(forwarded + used, sizeof(forwarded) - used, f, a);
    assert(n >= 0);
    assert((size_t)n < sizeof(forwarded) - used);
    used += (size_t)n;
    return n;
}
static vprintf_like_t printer = sink;
static int log_case, opened, closed, stat_calls;
static atomic_bool cancel_flag;
static bool handle_ready, cancel_during_read, cancel_during_stat;
static dev_fs_fat_handle_t handle = {.card = (void *)1, .mount_point = "/sdcard"};
TaskHandle_t xTaskGetCurrentTaskHandle(void)
{
    return task;
}
vprintf_like_t esp_log_set_vprintf(vprintf_like_t f)
{
    vprintf_like_t old = printer;
    printer = f;
    return old;
}
static void emit(const char *f, ...)
{
    va_list a;
    va_start(a, f);
    printer(f, a);
    va_end(a);
}
const char *esp_err_to_name(int e)
{
    (void)e;
    return "ESP_FAIL";
}
int esp_board_manager_init_device_by_name(const char *name)
{
    assert(!strcmp(name, "fs_sdcard"));
    if (log_case == 1) {
        emit("%s%c %s%s%s%s%s", "\033[0;31m", 'E', "(", "20", ") ", "sdmmc_cmd", ": ");
        task = (void *)2;
        emit("E (0) other: unrelated %d\n", 77);
        task = (void *)1;
        emit("send_op_cond returned %s (0x%x)", "ESP_ERR_TIMEOUT", 0x107);
        emit("%s", "\033[0m\n");
        emit("E (21) fs_fat: generic mount failure\n");
    } else if (log_case == 2) {
        emit("\033[0;31mE (20) sdmmc: bad response %d\033[0m\n", 42);
    } else if (log_case == 3) {
        emit("I (20) sdmmc: only info\n");
    }
    return ESP_FAIL;
}
int esp_board_manager_get_device_handle(const char *name, void **out)
{
    (void)name;
    *out = handle_ready ? &handle : NULL;
    return *out ? ESP_OK : ESP_FAIL;
}
bool esp_spiffs_mounted(const char *s)
{
    (void)s;
    return true;
}
int esp_vfs_spiffs_register(const esp_vfs_spiffs_conf_t *c)
{
    (void)c;
    return 0;
}
static DIR *fake_opendir(const char *path)
{
    assert(!strcmp(path, "/sdcard"));
    opened++;
    return (DIR *)1;
}
static struct dirent *fake_readdir(DIR *d)
{
    (void)d;
    if (cancel_during_read)
        atomic_store(&cancel_flag, true);
    if (cancel_during_stat) {
        static struct dirent ent;
        strcpy(ent.d_name, "folder");
        return &ent;
    }
    return NULL;
}
static int fake_closedir(DIR *d)
{
    (void)d;
    closed++;
    return 0;
}
static int fake_stat(const char *p, struct stat *s)
{
    (void)p;
    s->st_mode = 0040000;
    stat_calls++;
    if (cancel_during_stat)
        atomic_store(&cancel_flag, true);
    return 0;
}
int main(void)
{
    char detail[240];
    char names[TEST_DIRECTORY_LIMIT][TEST_NAME_SIZE];
    size_t count = 99;
    for (log_case = 1; log_case <= 3; log_case++) {
        used = 0;
        forwarded[0] = 0;
        assert(test_storage_sd(names, &count, &cancel_flag, detail, sizeof(detail)) == ESP_FAIL);
        assert(printer == sink);
        if (log_case == 1) {
            assert(strstr(detail, "ESP_ERR_TIMEOUT (0x107)"));
            assert(!strstr(detail, "unrelated"));
            assert(!strstr(detail, "generic"));
            assert(strstr(forwarded, "unrelated 77") && strstr(forwarded, "generic mount failure"));
            assert(!strchr(detail, '\033'));
        }
        if (log_case == 2)
            assert(strstr(detail, "bad response 42"));
        if (log_case == 3)
            assert(!strcmp(detail, "mount: ESP_FAIL (0xffffffff)"));
    }
    handle_ready = true;
    atomic_store(&cancel_flag, true);
    assert(test_storage_sd(names, &count, &cancel_flag, detail, sizeof(detail)) ==
           ESP_ERR_INVALID_STATE);
    assert(count == 0 && opened == 0);
    atomic_store(&cancel_flag, false);
    cancel_during_read = true;
    assert(test_storage_sd(names, &count, &cancel_flag, detail, sizeof(detail)) ==
           ESP_ERR_INVALID_STATE);
    assert(opened == 1 && closed == 1 && stat_calls == 0);
    atomic_store(&cancel_flag, false);
    cancel_during_read = false;
    assert(test_storage_sd(names, &count, &cancel_flag, detail, sizeof(detail)) == ESP_OK);
    assert(opened == 2 && closed == 2);
    atomic_store(&cancel_flag, false);
    cancel_during_stat = true;
    assert(test_storage_sd(names, &count, &cancel_flag, detail, sizeof(detail)) ==
           ESP_ERR_INVALID_STATE);
    assert(opened == 3 && closed == 3 && stat_calls == 1);
    puts("Log V1/V2, task filter, ANSI stripping, original forwarding/restoration, raw fallback "
         "and scan cancellation cleanup: PASS");
}
