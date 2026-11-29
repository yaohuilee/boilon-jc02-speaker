#pragma once

#include <stdbool.h>

#include "esp_err.h"

esp_err_t alarm_sound_init(void);
void alarm_sound_update(bool ringing, unsigned volume);
