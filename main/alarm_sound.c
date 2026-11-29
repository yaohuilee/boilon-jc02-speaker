#include "alarm_sound.h"

#include <math.h>
#include <stdatomic.h>

#include "board/audio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

enum {
    BLOCK_FRAMES = BOARD_AUDIO_RADIO_HZ / 100,
    TONE_BLOCKS = 18, NOTE_BLOCKS = 27, PHRASE_BLOCKS = 160,
};
static const char *const TAG = "jc02-alarm";
static const unsigned notes[] = {880, 1047, 1319};
static TaskHandle_t task;
static atomic_uint volume;

static void tone(int16_t *pcm, unsigned block)
{
    const unsigned note = block / NOTE_BLOCKS;
    const unsigned part = block % NOTE_BLOCKS;
    const int release_frames = BLOCK_FRAMES * TONE_BLOCKS;
    for (int i = 0; i < BLOCK_FRAMES; ++i) {
        const int position = (int)part * BLOCK_FRAMES + i;
        int16_t sample = 0;
        if (note < sizeof(notes) / sizeof(notes[0]) && position < release_frames) {
            const float attack = fminf(1.0f, position / (float)BLOCK_FRAMES);
            const float release = 1.0f - position / (float)release_frames;
            const unsigned phase = ((unsigned)position * notes[note]) % BOARD_AUDIO_RADIO_HZ;
            sample = (int16_t)(10000.0f * attack * release * release *
                               sinf(phase * (6.283185307f / BOARD_AUDIO_RADIO_HZ)));
        }
        pcm[2 * i] = pcm[2 * i + 1] = sample;
    }
}

static void sound_worker(void *context)
{
    static int16_t pcm[BLOCK_FRAMES * 2];
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        esp_err_t result = ESP_ERR_TIMEOUT;
        unsigned level;
        const TickType_t started = xTaskGetTickCount();
        while ((level = atomic_load(&volume)) != 0) {
            result = board_audio_start(BOARD_AUDIO_ALARM, level);
            if (result != ESP_ERR_TIMEOUT || xTaskGetTickCount() - started >= pdMS_TO_TICKS(5000)) break;
            vTaskDelay(pdMS_TO_TICKS(30));
        }
        if (result == ESP_OK) {
            for (unsigned block = 0; (level = atomic_load(&volume)) != 0 && result == ESP_OK;
                 block = (block + 1) % PHRASE_BLOCKS) {
                tone(pcm, block);
                result = board_audio_write(BOARD_AUDIO_ALARM, pcm, sizeof(pcm), level);
            }
            board_audio_stop(BOARD_AUDIO_ALARM);
        }
        if (result != ESP_OK && atomic_load(&volume)) {
            ESP_LOGW(TAG, "Ringtone unavailable: %s", esp_err_to_name(result));
        }
    }
}

esp_err_t alarm_sound_init(void)
{
    return xTaskCreate(sound_worker, "alarm", 8192, NULL, 4, &task) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

void alarm_sound_update(bool ringing, unsigned level)
{
    const unsigned target = ringing ? level : 0;
    const unsigned previous = atomic_exchange(&volume, target);
    if (task && target && !previous) xTaskNotifyGive(task);
}
