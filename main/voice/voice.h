#pragma once

#include "ui.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t voice_init(void);
void voice_page(bool open);
void voice_command(uint32_t session, UiVoiceAction action);
void voice_volume(unsigned volume);
bool voice_status(uint32_t session, UiDialogue *state, char code[UI_VOICE_CODE_SIZE],
                  UiVoiceCaptions *captions);

#ifdef __cplusplus
}
#endif
