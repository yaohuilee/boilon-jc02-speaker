#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    BOARD_AUDIO_NONE,
    BOARD_AUDIO_RADIO,
    BOARD_AUDIO_VOICE,
    BOARD_AUDIO_CHIME,
    BOARD_AUDIO_ALARM,
    BOARD_AUDIO_MUSIC,
} BoardAudioClient;

enum { BOARD_AUDIO_RADIO_HZ = 48000, BOARD_AUDIO_VOICE_HZ = 24000 };
enum { BOARD_AUDIO_MUSIC_QUEUE_MS = 80 };

void board_audio_init(void);
/* Start and stop from the session owner. ESP_ERR_TIMEOUT means the device is busy. */
esp_err_t board_audio_start(BoardAudioClient client, unsigned volume);
void board_audio_stop(BoardAudioClient client);
/* Enable the music amplifier after the DAC has settled with silence. */
esp_err_t board_audio_music_enable(void);
/* Signed 16-bit PCM, mono for voice and interleaved stereo for playback. */
esp_err_t board_audio_write(BoardAudioClient client, void *pcm, size_t bytes, unsigned volume);
esp_err_t board_audio_read_voice(int16_t *pcm, size_t samples);
esp_err_t board_audio_wait_voice_drain(void);

#ifdef __cplusplus
}
#endif
