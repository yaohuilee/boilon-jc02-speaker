#pragma once

#include "esp_err.h"
#include "render.h"

esp_err_t network_init(void);
unsigned network_update(const Ui *ui, UiDisplayData *display);
void network_stop(void);
