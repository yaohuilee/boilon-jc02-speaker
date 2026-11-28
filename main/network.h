#pragma once

#include "esp_err.h"
#include "render.h"

enum { NETWORK_IPV4_TEXT_SIZE = 16 };

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t network_init(void);
unsigned network_update(const Ui *ui, UiDisplayData *display);
bool network_station_ipv4(char address[NETWORK_IPV4_TEXT_SIZE]);
void network_stop(void);

#ifdef __cplusplus
}
#endif
