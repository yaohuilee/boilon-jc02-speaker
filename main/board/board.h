#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

enum { BOARD_KEYS = 3 };

esp_err_t board_init(void);
bool board_key(unsigned key);
esp_err_t board_backlight(unsigned percent);
esp_err_t board_present(const uint16_t *frame);
esp_err_t board_present_rows(const uint16_t *frame, int top, int bottom);
int board_battery(void);
void board_sleep(void);
