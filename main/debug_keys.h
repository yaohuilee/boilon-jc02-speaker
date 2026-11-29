#pragma once

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "render.h"
#include "ui.h"

esp_err_t debug_keys_init(void);
void debug_keys_poll(QueueHandle_t events, const Ui *ui, const UiDisplayData *display);
