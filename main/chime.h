#pragma once

#include "chime_schedule.h"
#include "esp_err.h"

esp_err_t chime_init(void);
bool chime_preview_playing(void);
void chime_update(time_t utc, UiChime mode, unsigned volume, bool foreground_audio,
                  bool preview_page, bool preview);
