#pragma once

#include "esp_err.h"
#include "ui.h"

esp_err_t radio_init(void);
void radio_request(uint32_t epoch, UiStation station, bool play, unsigned volume);
UiRadio radio_feedback(uint32_t epoch);
