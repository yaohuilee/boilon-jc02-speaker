#pragma once

#include <stdbool.h>

#include "esp_err.h"
#include "sdkconfig.h"

esp_err_t alarm_sound_init(void);
unsigned alarm_sound_load_volume(void);
esp_err_t alarm_sound_save_volume(unsigned level);
void alarm_sound_update(bool ringing, unsigned level);
#ifdef CONFIG_JC02_DEBUG_KEYS
unsigned alarm_sound_debug_blocks(void);
#endif
