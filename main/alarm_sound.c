#include "alarm_sound.h"

#include <math.h>
#include <stdatomic.h>

#include "board/audio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "ui.h"

enum {
    BLOCK_FRAMES = BOARD_AUDIO_RADIO_HZ / 100,
    TONE_BLOCKS = 18, NOTE_BLOCKS = 27, PHRASE_BLOCKS = 160,
};
static const char *const TAG = "jc02-alarm";
static const unsigned notes[] = {880, 1047, 1319};
static TaskHandle_t task;
static atomic_uint volume;
static atomic_bool scheduled_ringing;
#ifdef CONFIG_JC02_DEBUG_KEYS
static atomic_uint written_blocks;

unsigned alarm_sound_debug_blocks(void)
{
    return atomic_load(&written_blocks);
}
#endif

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
            bool scheduled = atomic_load(&scheduled_ringing);
            for (unsigned block = 0; (level = atomic_load(&volume)) != 0 && result == ESP_OK;
                 block = (block + 1) % PHRASE_BLOCKS) {
                const bool current = atomic_load(&scheduled_ringing);
                if (current != scheduled) {
                    block = 0;
                    scheduled = current;
                }
                tone(pcm, block);
                result = board_audio_write(BOARD_AUDIO_ALARM, pcm, sizeof(pcm), level);
#ifdef CONFIG_JC02_DEBUG_KEYS
                if (result == ESP_OK) atomic_fetch_add(&written_blocks, 1);
#endif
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
    atomic_store(&scheduled_ringing, ringing);
    const unsigned previous = atomic_exchange(&volume, level);
    if (task && level && !previous) xTaskNotifyGive(task);
}

unsigned alarm_sound_load_volume(void)
{
    nvs_handle_t handle;
    uint8_t level = UI_ALARM_VOLUME_DEFAULT;
    if (nvs_open("jc02_ui", NVS_READONLY, &handle) == ESP_OK) {
        esp_err_t result = nvs_get_u8(handle, "alarm_volume", &level);
        nvs_close(handle);
        if (result != ESP_OK || level < UI_ALARM_VOLUME_MIN || level > 100) {
            level = UI_ALARM_VOLUME_DEFAULT;
        }
    }
    return level;
}

esp_err_t alarm_sound_save_volume(unsigned level)
{
    nvs_handle_t handle;
    esp_err_t result = nvs_open("jc02_ui", NVS_READWRITE, &handle);
    if (result != ESP_OK) return result;
    result = nvs_set_u8(handle, "alarm_volume", level);
    if (result == ESP_OK) result = nvs_commit(handle);
    nvs_close(handle);
    return result;
}
