#pragma once

#include <stdbool.h>

extern bool monitor_chinese;
#define MONITOR_TR(chinese, english) (monitor_chinese ? (chinese) : (english))
