#pragma once

#include <stdbool.h>

#include "esp_err.h"
#include "music_catalog.h"
#include "sdkconfig.h"

esp_err_t music_init(void);
// Session zero closes the card. A negative track stops playback but leaves the catalog open.
void music_request(uint32_t session, uint32_t epoch, int track, unsigned volume);
unsigned music_catalog(uint32_t session, unsigned known, MusicCatalog *catalog);
MusicPlayback music_feedback(uint32_t session, uint32_t epoch);
#ifdef CONFIG_JC02_DEBUG_KEYS
uint32_t music_pcm_frames(void);
#endif
