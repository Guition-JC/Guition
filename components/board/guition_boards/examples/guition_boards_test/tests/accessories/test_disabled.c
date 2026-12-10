#include <assert.h>
#include "../../main/test_accessories.c"
int main(void) {
 assert(!test_strip_supported()&&!test_knob_supported());
 assert(test_strip_start()==ESP_ERR_NOT_SUPPORTED);
 assert(test_knob_start()==ESP_ERR_NOT_SUPPORTED);
 assert(test_strip_set_hsv(0,0,0)==ESP_ERR_NOT_SUPPORTED);
 assert(test_strip_stop()==ESP_OK && test_knob_stop()==ESP_OK);
 int count=1,direction=1; test_knob_read(&count,&direction); assert(!count&&!direction);
}
