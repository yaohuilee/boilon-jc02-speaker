#pragma once

#include "esp_err.h"

#define SD_CARD_PATH "/sd"

esp_err_t sd_card_init(void);
esp_err_t sd_card_acquire(void);
void sd_card_release(void);
