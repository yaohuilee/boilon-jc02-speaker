#include "local_tts.h"

#include <stdbool.h>
#include <string.h>

#include "esp_log.h"
#include "esp_partition.h"
#include "esp_tts.h"
#include "esp_tts_voice_template.h"
#include "mbedtls/sha256.h"
#include "xiaole_model.h"

static const char *const TAG = "jc02-tts";

static esp_err_t validate_model(const void *model)
{
    static bool verified;
    static const unsigned char expected[32] = XIAOLE_MODEL_SHA256;
    if (verified) return ESP_OK;

    unsigned char actual[sizeof(expected)];
    if (mbedtls_sha256(model, XIAOLE_MODEL_BYTES, actual, 0) != 0) return ESP_FAIL;
    if (memcmp(actual, expected, sizeof(actual)) != 0) {
        ESP_LOGE(TAG, "Xiaole data in voice_data is missing or has the wrong SHA-256");
        return ESP_ERR_INVALID_CRC;
    }
    verified = true;
    return ESP_OK;
}

static esp_err_t synthesize(esp_tts_handle_t handle, const char *text, LocalTtsOutput output, void *context)
{
    if (!esp_tts_parse_chinese(handle, text)) return ESP_ERR_INVALID_ARG;

    esp_err_t result = ESP_OK;
    bool produced_audio = false;
    while (result == ESP_OK) {
        int samples = 0;
        const int16_t *pcm = esp_tts_stream_play(handle, &samples, 2);
        if (samples == 0) break;
        if (!pcm || samples < 0) {
            result = ESP_FAIL;
            break;
        }
        result = output(context, pcm, (size_t)samples);
        produced_audio = true;
    }
    esp_tts_stream_reset(handle);
    return result == ESP_OK && !produced_audio ? ESP_FAIL : result;
}

esp_err_t local_tts_speak(const char *text, LocalTtsOutput output, void *context)
{
    if (!text || !*text || !output) return ESP_ERR_INVALID_ARG;
    const esp_partition_t *partition = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_UNDEFINED, "voice_data");
    if (!partition) return ESP_ERR_NOT_FOUND;
    if (partition->size < XIAOLE_MODEL_BYTES) return ESP_ERR_INVALID_SIZE;

    const void *model;
    esp_partition_mmap_handle_t mapping;
    esp_err_t result = esp_partition_mmap(partition, 0, XIAOLE_MODEL_BYTES,
                                         ESP_PARTITION_MMAP_DATA, &model, &mapping);
    if (result != ESP_OK) return result;
    result = validate_model(model);
    if (result == ESP_OK) {
        esp_tts_voice_t *voice = esp_tts_voice_set_init(&esp_tts_voice_template, (void *)model);
        if (!voice) {
            result = ESP_ERR_NO_MEM;
        } else {
            result = ESP_ERR_NOT_SUPPORTED;
            if (voice->sample_rate == LOCAL_TTS_HZ && voice->bit_width == 16) {
                esp_tts_handle_t handle = esp_tts_create(voice);
                result = ESP_ERR_NO_MEM;
                if (handle) {
                    result = synthesize(handle, text, output, context);
                    esp_tts_destroy(handle);
                }
            }
            esp_tts_voice_set_free(voice);
        }
    }
    esp_partition_munmap(mapping);
    return result;
}
