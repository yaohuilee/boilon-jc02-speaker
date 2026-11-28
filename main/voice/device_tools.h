#pragma once

#include "ui.h"

#ifdef __cplusplus
#include <string>
#include "cJSON.h"

std::string device_tools_handle(const cJSON* request, uint32_t session);
extern "C" {
#endif

void voice_device_tools_update(Ui *ui, int battery_percent);

#ifdef __cplusplus
}
#endif
