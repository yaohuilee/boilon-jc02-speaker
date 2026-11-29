#pragma once

#include "esp_err.h"
#include "ui.h"

esp_err_t radio_init(void);
typedef enum { RADIO_PROBE_OK, RADIO_PROBE_UNREACHABLE, RADIO_PROBE_UNSUPPORTED } RadioProbe;

void radio_request(uint32_t epoch, const RadioStation *station, bool play, unsigned volume);
RadioProbe radio_probe(const char *url);
UiRadio radio_feedback(uint32_t epoch);
