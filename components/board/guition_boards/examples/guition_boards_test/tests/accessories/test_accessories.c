#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../main/test_accessories.c"

static int strip_refs, knob_refs, pixels, clears, refreshes;
static bool timer_context;
static int semaphore_count, semaphore_allocations, timer_creations;
static int fail_semaphore, fail_timer_create, fail_timer_start;
static esp_timer_create_args_t timer_args;
SemaphoreHandle_t xSemaphoreCreateBinary(void)
{ if (fail_semaphore) return NULL; ++semaphore_allocations; return (void *)3; }
void vSemaphoreDelete(SemaphoreHandle_t sem)
{ assert(sem == (void *)3); --semaphore_allocations; }
int xSemaphoreGive(SemaphoreHandle_t sem)
{ assert(sem == (void *)3 && timer_context); ++semaphore_count; return 1; }
int xSemaphoreTake(SemaphoreHandle_t sem, unsigned timeout)
{ assert(sem == (void *)3 && !timer_context && timeout == portMAX_DELAY); assert(semaphore_count == 1); --semaphore_count; return 1; }
esp_err_t esp_timer_create(const esp_timer_create_args_t *args, esp_timer_handle_t *out)
{ if (fail_timer_create) return ESP_FAIL; assert(args->dispatch_method == ESP_TIMER_TASK); timer_args = *args; *out = (void *)4; ++timer_creations; return ESP_OK; }
esp_err_t esp_timer_start_once(esp_timer_handle_t timer, uint64_t delay)
{ assert(timer == (void *)4 && delay && !timer_context); if (fail_timer_start) return ESP_FAIL; timer_context = true; timer_args.callback(timer_args.arg); timer_context = false; return ESP_OK; }
static int fail_init, fail_handle, fail_clear, fail_pixel, fail_refresh, fail_register, fail_release;
static bool present = true;
static dev_led_strip_config_t config = {.strip_config.max_leds = 12};
static dev_led_strip_handles_t strip_handle = {(void *)1};
static dev_knob_handles_t knob_handle = {(void *)2};
static knob_cb_t callbacks[2];
static void *arguments[2];
static uint16_t expected_h;
static uint8_t expected_s, expected_v;
bool esp_board_manager_check_name(const char *name) {(void)name; return present;}
esp_err_t esp_board_manager_get_device_config(const char *name, void **out)
{assert(!strcmp(name,"led_strip")); *out=&config; return ESP_OK;}
esp_err_t esp_board_manager_init_device_by_name(const char *name)
{
 if(!strcmp(name,"knob")) assert(timer_context);
 if(fail_init) return ESP_FAIL;
 if(!strcmp(name,"led_strip")) ++strip_refs; else {assert(!strcmp(name,"knob")); ++knob_refs;}
 return ESP_OK;
}
esp_err_t esp_board_manager_get_device_handle(const char *name, void **out)
{
 if(!strcmp(name,"knob")) assert(timer_context);
 if(fail_handle) return ESP_FAIL;
 *out=!strcmp(name,"led_strip")?(void *)&strip_handle:(void *)&knob_handle; return ESP_OK;
}
esp_err_t esp_board_manager_deinit_device_by_name(const char *name)
{
 if(!strcmp(name,"knob")) assert(timer_context);
 if(fail_release) return ESP_FAIL;
 if(!strcmp(name,"led_strip")) {assert(strip_refs>0); --strip_refs;}
 else {assert(knob_refs>0); --knob_refs;}
 return ESP_OK;
}
esp_err_t led_strip_clear(led_strip_handle_t h)
{assert(h==(void *)1); ++clears; return fail_clear?ESP_FAIL:ESP_OK;}
esp_err_t led_strip_refresh(led_strip_handle_t h)
{assert(h==(void *)1); ++refreshes; return fail_refresh?ESP_FAIL:ESP_OK;}
esp_err_t led_strip_set_pixel_hsv(led_strip_handle_t h,uint32_t i,uint16_t hue,uint8_t s,uint8_t v)
{assert(h==(void *)1 && i<config.strip_config.max_leds); assert(hue==expected_h && s==expected_s && v==expected_v); ++pixels; return fail_pixel?ESP_FAIL:ESP_OK;}
esp_err_t iot_knob_register_cb(knob_handle_t h,knob_event_t e,knob_cb_t cb,void *data)
{assert(h==(void *)2); if(fail_register && e==KNOB_RIGHT) return ESP_FAIL; callbacks[e]=cb; arguments[e]=data; return ESP_OK;}
esp_err_t iot_knob_unregister_cb(knob_handle_t h,knob_event_t e)
{assert(h==(void *)2 && timer_context); callbacks[e]=NULL; arguments[e]=NULL; return ESP_OK;}
static void rotate(knob_event_t e) {assert(callbacks[e]); callbacks[e]((void *)2,arguments[e]);}
int main(void)
{
 assert(test_knob_stop()==ESP_OK && !semaphore_allocations && !timer_creations);
 fail_semaphore=1; assert(test_knob_start()==ESP_ERR_NO_MEM); fail_semaphore=0;
 fail_timer_create=1; assert(test_knob_start()==ESP_FAIL && !semaphore_allocations); fail_timer_create=0;
 fail_timer_start=1; assert(test_knob_start()==ESP_FAIL && !knob_refs); fail_timer_start=0;
 assert(semaphore_allocations==1 && timer_creations==1);
 present=false; assert(!test_strip_supported()&&!test_knob_supported());
 assert(test_strip_start()==ESP_ERR_NOT_SUPPORTED && test_knob_start()==ESP_ERR_NOT_SUPPORTED); present=true;
 fail_init=1; assert(test_strip_start()==ESP_FAIL && test_knob_start()==ESP_FAIL); fail_init=0;
 fail_handle=1; assert(test_strip_start()==ESP_FAIL && test_knob_start()==ESP_FAIL); fail_handle=0;
 assert(!strip_refs&&!knob_refs);
 fail_clear=1; assert(test_strip_start()==ESP_FAIL && !strip_refs); fail_clear=0;
 assert(test_strip_start()==ESP_OK && strip_refs==1);
 assert(test_strip_start()==ESP_ERR_INVALID_STATE && strip_refs==1);
 assert(test_strip_set_hsv(360,0,0)==ESP_ERR_INVALID_ARG);
 expected_h=359; expected_s=255; expected_v=64;
 assert(test_strip_set_hsv(expected_h,expected_s,expected_v)==ESP_OK && pixels==12 && refreshes==1);
 fail_pixel=1; assert(test_strip_set_hsv(expected_h,expected_s,expected_v)==ESP_FAIL && refreshes==1); fail_pixel=0;
 fail_refresh=1; assert(test_strip_set_hsv(expected_h,expected_s,expected_v)==ESP_FAIL); fail_refresh=0;
 fail_release=1; assert(test_strip_stop()==ESP_FAIL && strip_refs==1); fail_release=0;
 assert(test_strip_stop()==ESP_OK && !strip_refs); assert(test_strip_stop()==ESP_OK);
 assert(test_strip_set_hsv(0,0,0)==ESP_ERR_INVALID_STATE);
 fail_register=1; assert(test_knob_start()==ESP_FAIL && !knob_refs && !callbacks[0]); fail_register=0;
 assert(test_knob_start()==ESP_OK && knob_refs==1);
 assert(test_knob_start()==ESP_ERR_INVALID_STATE && knob_refs==1);
 int count,direction; test_knob_read(&count,&direction); assert(!count&&!direction);
 for(int i=0;i<200;++i) rotate(KNOB_RIGHT);
 rotate(KNOB_LEFT); test_knob_read(&count,&direction); assert(count==199 && direction==-1);
 knob_count=INT_MAX; rotate(KNOB_RIGHT); test_knob_read(&count,&direction); assert(count==INT_MAX && direction==1);
 knob_count=INT_MIN; rotate(KNOB_LEFT); test_knob_read(&count,&direction); assert(count==INT_MIN && direction==-1);
 knob_cb_t late=callbacks[0]; void *late_arg=arguments[0];
 fail_release=1; assert(test_knob_stop()==ESP_FAIL && knob_refs==1); fail_release=0;
 assert(test_knob_stop()==ESP_OK && !knob_refs && !callbacks[0]&&!callbacks[1]);
 late((void *)2,late_arg); test_knob_read(&count,&direction); assert(count==INT_MIN);
 assert(test_knob_start()==ESP_OK); test_knob_read(&count,&direction); assert(!count&&!direction);
 assert(test_knob_stop()==ESP_OK && test_knob_stop()==ESP_OK);
 assert(semaphore_allocations==1 && timer_creations==1 && semaphore_count==0);
 puts("Accessories: HSV range/pixels/errors, BM reference cleanup, knob direction/count/saturation/reentry PASS");
}
