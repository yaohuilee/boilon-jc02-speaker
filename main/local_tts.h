#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

enum { LOCAL_TTS_HZ = 16000 };

typedef esp_err_t (*LocalTtsOutput)(void *context, const int16_t *pcm, size_t samples);

/* Call from the audio worker. The callback may cancel by returning an error. */
esp_err_t local_tts_speak(const char *text, LocalTtsOutput output, void *context);
