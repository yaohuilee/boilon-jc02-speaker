#include "chime.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "board/audio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "local_tts.h"

enum {
    CLIP_MELODY, CLIP_STRIKE, CLIP_COUNT,
    CLIP_TABLE_BYTES = (CLIP_COUNT + 1) * sizeof(uint32_t),
    SOURCE_HZ = 24000, UPSAMPLE = BOARD_AUDIO_RADIO_HZ / SOURCE_HZ, BLOCK_SAMPLES = SOURCE_HZ / 100,
    TTS_UPSAMPLE = BOARD_AUDIO_RADIO_HZ / LOCAL_TTS_HZ, TTS_BLOCK_SAMPLES = LOCAL_TTS_HZ / 100,
    VOLUME_MASK = 0x7f, MODE_SHIFT = 7, MODE_MASK = 3 << MODE_SHIFT,
    FOREGROUND_AUDIO = 1 << 9, PREVIEW_PAGE = 1 << 10,
};
_Static_assert(UPSAMPLE * SOURCE_HZ == BOARD_AUDIO_RADIO_HZ, "chime sample rates must be divisible");
_Static_assert(TTS_UPSAMPLE * LOCAL_TTS_HZ == BOARD_AUDIO_RADIO_HZ, "TTS sample rates must be divisible");

typedef struct {
    time_t boundary;
    TickType_t queued;
    UiChime mode;
    unsigned hour;
    unsigned prompt_generation, prompt_slot, prompt_preview_id;
    char text[PROMPT_TEXT_BYTES];
} ChimeRequest;

typedef struct {
    const ChimeRequest *request;
    int previous;
} ChimeSpeech;

extern const uint8_t chime_audio[] asm("_binary_chime_audio_bin_start");
extern const uint8_t chime_audio_end[] asm("_binary_chime_audio_bin_end");
static const char *const TAG = "jc02-chime";
static QueueHandle_t requests;
static atomic_uint playback;
static atomic_uint prompt_generation;
static atomic_uint prompt_preview;
static atomic_bool preview_playing;

static uint32_t clip_offset(unsigned index)
{
    uint32_t offset;
    // ESP32-S3 and the embedded offset table both use little endian.
    memcpy(&offset, chime_audio + index * sizeof(offset), sizeof(offset));
    return offset;
}

static bool asset_valid(void)
{
    const size_t bytes = chime_audio_end - chime_audio;
    if (bytes <= CLIP_TABLE_BYTES || clip_offset(0) != CLIP_TABLE_BYTES ||
        clip_offset(CLIP_COUNT) != bytes) return false;
    for (unsigned i = 0; i < CLIP_COUNT; ++i) {
        if (clip_offset(i) >= clip_offset(i + 1)) return false;
    }
    return true;
}

static int decode_adpcm(unsigned nibble, int *value, int *index)
{
    static const int steps[] = {
        7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31,
        34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130,
        143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449,
        494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411,
        1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026,
        4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487,
        12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
    };
    static const int index_adjust[] = {-1, -1, -1, -1, 2, 4, 6, 8};
    const int step = steps[*index];
    const int delta = (step >> 3) + ((nibble & 4) ? step : 0) +
                      ((nibble & 2) ? step >> 1 : 0) + ((nibble & 1) ? step >> 2 : 0);
    *value += nibble & 8 ? -delta : delta;
    if (*value > INT16_MAX) *value = INT16_MAX;
    if (*value < INT16_MIN) *value = INT16_MIN;
    *index += index_adjust[nibble & 7];
    if (*index < 0) *index = 0;
    if (*index > 88) *index = 88;
    return *value;
}

static bool selected(const ChimeRequest *request, unsigned status)
{
    if (!(status & VOLUME_MASK)) return false;
    if (request->prompt_preview_id) return request->prompt_preview_id == atomic_load(&prompt_preview);
    if (request->prompt_generation) return request->prompt_generation == atomic_load(&prompt_generation);
    return ((status & MODE_MASK) >> MODE_SHIFT) == request->mode && (request->boundary || (status & PREVIEW_PAGE));
}

static unsigned available_volume(const ChimeRequest *request)
{
    const unsigned status = atomic_load(&playback);
    return selected(request, status) && !(status & FOREGROUND_AUDIO) ? status & VOLUME_MASK : 0;
}

static int16_t *interpolate_stereo(int16_t *out, int previous, int value, int factor)
{
    for (int phase = 1; phase <= factor; ++phase) {
        const int16_t sample = previous + (value - previous) * phase / factor;
        *out++ = sample;
        *out++ = sample;
    }
    return out;
}

static esp_err_t play_speech_pcm(void *context, const int16_t *mono, size_t samples)
{
    ChimeSpeech *speech = context;
    int16_t pcm[TTS_BLOCK_SAMPLES * TTS_UPSAMPLE * 2];
    while (samples) {
        const unsigned volume = available_volume(speech->request);
        if (!volume) return ESP_ERR_INVALID_STATE;
        const size_t count = samples < TTS_BLOCK_SAMPLES ? samples : TTS_BLOCK_SAMPLES;
        int16_t *out = pcm;
        for (size_t i = 0; i < count; ++i) {
            out = interpolate_stereo(out, speech->previous, *mono, TTS_UPSAMPLE);
            speech->previous = *mono++;
        }
        const esp_err_t result = board_audio_write(BOARD_AUDIO_CHIME, pcm, (out - pcm) * sizeof(*pcm), volume);
        if (result != ESP_OK) return result;
        samples -= count;
    }
    return ESP_OK;
}

static esp_err_t speak(const ChimeRequest *request, const char *text)
{
    if (!available_volume(request)) return ESP_ERR_INVALID_STATE;
    ChimeSpeech speech = {.request = request};
    return local_tts_speak(text, play_speech_pcm, &speech);
}

static esp_err_t speak_hour(const ChimeRequest *request)
{
    static const char *const hours[] = {
        "零", "一", "两", "三", "四", "五", "六", "七", "八", "九", "十", "十一",
        "十二", "十三", "十四", "十五", "十六", "十七", "十八", "十九",
        "二十", "二十一", "二十二", "二十三",
    };
    if (request->hour >= sizeof(hours) / sizeof(hours[0])) return ESP_ERR_INVALID_ARG;
    char text[40];
    snprintf(text, sizeof(text), "现在是%s点整。", hours[request->hour]);
    return speak(request, text);
}

static esp_err_t play_clip(const ChimeRequest *request, unsigned clip)
{
    const uint8_t *encoded = chime_audio + clip_offset(clip);
    const uint8_t *end = chime_audio + clip_offset(clip + 1);
    int16_t pcm[BLOCK_SAMPLES * UPSAMPLE * 2];
    int predictor = 0, step = 0;
    while (encoded < end) {
        const unsigned volume = available_volume(request);
        if (!volume) return ESP_ERR_INVALID_STATE;
        int16_t *out = pcm;
        for (unsigned i = 0; i < BLOCK_SAMPLES / 2 && encoded < end; ++i, ++encoded) {
            const unsigned nibbles[] = {*encoded >> 4, *encoded & 15};
            for (unsigned n = 0; n < 2; ++n) {
                const int previous = predictor;
                const int value = decode_adpcm(nibbles[n], &predictor, &step);
                out = interpolate_stereo(out, previous, value, UPSAMPLE);
            }
        }
        const esp_err_t result = board_audio_write(BOARD_AUDIO_CHIME, pcm, (out - pcm) * sizeof(*pcm), volume);
        if (result != ESP_OK) return result;
    }
    return ESP_OK;
}

static esp_err_t play_chime(const ChimeRequest *request)
{
    if (request->prompt_generation || request->prompt_preview_id) return speak(request, request->text);
    if (request->mode == UI_CHIME_VOICE) return speak_hour(request);
    esp_err_t result = play_clip(request, CLIP_MELODY);
    const unsigned strikes = request->hour % 12 ? request->hour % 12 : 12;
    for (unsigned i = 0; i < strikes && result == ESP_OK; ++i) result = play_clip(request, CLIP_STRIKE);
    return result;
}

static esp_err_t claim_audio(const ChimeRequest *request)
{
    const TickType_t patience = pdMS_TO_TICKS(request->boundary ? CHIME_GRACE_SECONDS * 1000 : 1000);
    for (;;) {
        const unsigned status = atomic_load(&playback);
        if (!selected(request, status)) return ESP_ERR_INVALID_STATE;
        if (xTaskGetTickCount() - request->queued >= patience) return ESP_ERR_TIMEOUT;
        if (request->boundary) {
            const time_t utc = time(NULL);
            if (utc < request->boundary || utc - request->boundary >= CHIME_GRACE_SECONDS) return ESP_ERR_TIMEOUT;
        }
        if (!(status & FOREGROUND_AUDIO)) {
            const esp_err_t result = board_audio_start(BOARD_AUDIO_CHIME, status & VOLUME_MASK);
            if (result != ESP_ERR_TIMEOUT) return result;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

static void chime_worker(void *context)
{
    for (;;) {
        ChimeRequest request;
        if (xQueueReceive(requests, &request, portMAX_DELAY) != pdTRUE) continue;
        const bool prompt_preview_requested = request.prompt_preview_id != 0;
        const bool prompt = request.prompt_generation != 0;
        const char *label = prompt_preview_requested ? "Voice reminder preview" : prompt ? "Voice reminder" : "Chime";
        esp_err_t result = claim_audio(&request);
        if (result == ESP_OK) {
            atomic_store(&preview_playing, !request.boundary && !prompt_preview_requested);
            if (prompt_preview_requested) ESP_LOGI(TAG, "Voice reminder preview started");
            else if (prompt) ESP_LOGI(TAG, "Voice reminder started: slot=%u", request.prompt_slot);
            else ESP_LOGI(TAG, "%s: %s at %02u:00", request.boundary ? "hourly" : "preview",
                          request.mode == UI_CHIME_VOICE ? "voice" : "Jianghan bell", request.hour);
            result = play_chime(&request);
            // Let the queued PCM finish without holding up radio or voice startup.
            if (result == ESP_OK && available_volume(&request)) vTaskDelay(pdMS_TO_TICKS(35));
            board_audio_stop(BOARD_AUDIO_CHIME);
            atomic_store(&preview_playing, false);
            if (result == ESP_OK) ESP_LOGI(TAG, "%s playback completed", label);
        }
        if (prompt_preview_requested) {
            unsigned completed_id = request.prompt_preview_id;
            atomic_compare_exchange_strong(&prompt_preview, &completed_id, 0);
        }
        if (result == ESP_ERR_TIMEOUT) ESP_LOGI(TAG, "%s expired while audio was busy", label);
        else if (result != ESP_OK && result != ESP_ERR_INVALID_STATE) {
            ESP_LOGW(TAG, "%s failed: %s", label, esp_err_to_name(result));
        }
    }
}

esp_err_t chime_init(void)
{
    if (!asset_valid()) return ESP_ERR_INVALID_SIZE;
    requests = xQueueCreate(PROMPT_LIMIT + 2, sizeof(ChimeRequest));
    if (!requests) return ESP_ERR_NO_MEM;
    if (xTaskCreate(chime_worker, "chime", 8192, NULL, 4, NULL) == pdPASS) return ESP_OK;
    vQueueDelete(requests);
    requests = NULL;
    return ESP_ERR_NO_MEM;
}

bool chime_preview_playing(void)
{
    return atomic_load(&preview_playing);
}

void chime_prompt_settings(unsigned generation)
{
    atomic_store(&prompt_generation, generation);
}

void chime_prompt_preview_start(const char *text)
{
    static unsigned next_id;
    if (!requests || !*text || chime_prompt_preview_active()) return;
    if (++next_id == 0) ++next_id;
    ChimeRequest request = {.queued = xTaskGetTickCount(), .prompt_preview_id = next_id};
    snprintf(request.text, sizeof(request.text), "%s", text);
    atomic_store(&prompt_preview, next_id);
    if (xQueueSend(requests, &request, 0) != pdTRUE) chime_prompt_preview_cancel();
}

void chime_prompt_preview_cancel(void)
{
    atomic_store(&prompt_preview, 0);
}

bool chime_prompt_preview_active(void)
{
    return atomic_load(&prompt_preview) != 0;
}

void chime_prompt_queue(time_t boundary, const PromptList *list, unsigned due, unsigned generation)
{
    if (!requests || !due || !generation) return;
    ChimeRequest request = {.boundary = boundary, .queued = xTaskGetTickCount(), .prompt_generation = generation};
    for (unsigned slot = 0; slot < PROMPT_LIMIT; ++slot) {
        if (!(due & (1u << slot))) continue;
        request.prompt_slot = slot;
        memcpy(request.text, list->slots[slot].text, sizeof(request.text));
        if (xQueueSend(requests, &request, 0) != pdTRUE) ESP_LOGW(TAG, "Voice reminder queue full: slot=%u", slot);
    }
}

void chime_update(time_t utc, UiChime mode, unsigned volume, bool foreground_audio,
                  bool preview_page, bool preview)
{
    static ChimeClock clock;
    if (!requests) return;
    atomic_store(&playback, ((unsigned)mode << MODE_SHIFT) | volume |
                            (foreground_audio ? FOREGROUND_AUDIO : 0) | (preview_page ? PREVIEW_PAGE : 0));
    const time_t boundary = chime_clock_tick(&clock, utc);
    if (!volume || mode == UI_CHIME_OFF || (!preview && !boundary)) return;
    if (preview && chime_preview_playing()) return;
    const int hour = chime_local_hour(utc);
    if (!preview && (hour < 0 || !chime_hour_enabled(mode, hour))) return;
    const ChimeRequest request = {
        .boundary = preview ? 0 : boundary,
        .queued = xTaskGetTickCount(),
        .mode = mode,
        .hour = hour < 0 ? 8 : (unsigned)hour,
    };
    if (xQueueSend(requests, &request, 0) != pdTRUE) ESP_LOGW(TAG, "Chime queue full");
}
