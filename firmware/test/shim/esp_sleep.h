#pragma once
#include "Arduino.h"
typedef int esp_sleep_wakeup_cause_t; typedef int gpio_num_t; enum { ESP_SLEEP_WAKEUP_EXT0 = 2 };
esp_sleep_wakeup_cause_t esp_sleep_get_wakeup_cause(); void esp_sleep_enable_timer_wakeup(uint64_t); void esp_sleep_enable_ext0_wakeup(gpio_num_t,int); void esp_deep_sleep_start();
