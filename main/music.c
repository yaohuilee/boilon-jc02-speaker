#include "music.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board/audio.h"
#include "board/sd_card.h"
#include "esp_ae_rate_cvt.h"
#include "esp_audio_simple_dec.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mp3_dec.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "music_files.h"
#include "nvs.h"

enum {
    INPUT_BYTES = 8192,
    MP3_FRAME_SAMPLES = 1152, OUTPUT_FRAMES = 7104, WRITE_FRAMES = BOARD_AUDIO_RADIO_HZ / 100,
    FADE_FRAMES = WRITE_FRAMES * 2, SILENCE_BLOCKS = BOARD_AUDIO_MUSIC_QUEUE_MS / 10,
};
static const char *const TAG = "jc02-music";

typedef struct {
    uint32_t session, epoch;
    int track;
    unsigned volume;
} Request;
typedef struct {
    MusicFiles files;
    MusicCatalog catalog;
    uint8_t input[INPUT_BYTES];
    int16_t decoded[MP3_FRAME_SAMPLES * 2], output[OUTPUT_FRAMES * 2];
    int16_t transition[FADE_FRAMES * 2];
    int16_t dma[WRITE_FRAMES * 2];
} MusicBuffers;

typedef struct {
    bool opened;
    unsigned volume;
    int16_t last[2];
    unsigned pending;
} MusicOutput;

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static TaskHandle_t worker;
static MusicBuffers *buffers;
static Request requested;
static uint32_t catalog_session, playback_session, playback_epoch;
static unsigned catalog_revision;
static MusicPlayback playback_state;
static MusicCatalog published_catalog;

enum { MUSIC_PREFS_VERSION = 1 };
typedef struct { uint8_t version; MusicPrefs value; } StoredMusicPrefs;

MusicPrefs music_load_prefs(void)
{
    nvs_handle_t nvs;
    if (nvs_open("jc02_ui", NVS_READONLY, &nvs) != ESP_OK) return (MusicPrefs){0};
    StoredMusicPrefs saved;
    size_t size = sizeof(saved);
    const esp_err_t result = nvs_get_blob(nvs, "music", &saved, &size);
    nvs_close(nvs);
    return result == ESP_OK && size == sizeof(saved) && saved.version == MUSIC_PREFS_VERSION &&
           saved.value.mode < MUSIC_MODE_COUNT ? saved.value : (MusicPrefs){0};
}

esp_err_t music_save_prefs(MusicPrefs prefs)
{
    nvs_handle_t nvs;
    esp_err_t result = nvs_open("jc02_ui", NVS_READWRITE, &nvs);
    if (result != ESP_OK) return result;
    const StoredMusicPrefs saved = {.version = MUSIC_PREFS_VERSION, .value = prefs};
    result = nvs_set_blob(nvs, "music", &saved, sizeof(saved));
    if (result == ESP_OK) result = nvs_commit(nvs);
    nvs_close(nvs);
    return result;
}

#ifdef CONFIG_JC02_DEBUG_KEYS
static atomic_uint pcm_frames;

uint32_t music_pcm_frames(void)
{
    return atomic_load_explicit(&pcm_frames, memory_order_relaxed);
}
#endif

static Request request_now(void)
{
    portENTER_CRITICAL(&lock);
    const Request request = requested;
    portEXIT_CRITICAL(&lock);
    return request;
}

void music_request(uint32_t session, uint32_t epoch, int track, unsigned volume)
{
    if (!worker) return;
    portENTER_CRITICAL(&lock);
    const bool changed = session != requested.session || epoch != requested.epoch || track != requested.track;
    requested = (Request){session, epoch, track, volume};
    portEXIT_CRITICAL(&lock);
    if (changed) xTaskNotifyGive(worker);
}

unsigned music_catalog(uint32_t session, unsigned known, MusicCatalog *catalog)
{
    if (!worker && !known) {
        *catalog = (MusicCatalog){.state = MUSIC_CARD_ERROR};
        return 1;
    }
    portENTER_CRITICAL(&lock);
    const unsigned revision = catalog_revision;
    if (catalog_session == session && revision != known) {
        *catalog = published_catalog;
        known = revision;
    }
    portEXIT_CRITICAL(&lock);
    return known;
}

MusicPlayback music_feedback(uint32_t session, uint32_t epoch)
{
    portENTER_CRITICAL(&lock);
    const MusicPlayback state = playback_session == session && playback_epoch == epoch ? playback_state : MUSIC_STARTING;
    portEXIT_CRITICAL(&lock);
    return state;
}

static void publish_catalog(uint32_t session)
{
    portENTER_CRITICAL(&lock);
    if (requested.session == session) {
        published_catalog = buffers->catalog;
        catalog_session = session;
        if (++catalog_revision == 0) ++catalog_revision;
    }
    portEXIT_CRITICAL(&lock);
}

static void publish_playback(Request request, MusicPlayback state)
{
    portENTER_CRITICAL(&lock);
    if (requested.session == request.session && requested.epoch == request.epoch) {
        playback_session = request.session;
        playback_epoch = request.epoch;
        playback_state = state;
    }
    portEXIT_CRITICAL(&lock);
}

static bool playing(Request request, unsigned *volume)
{
    const Request current = request_now();
    if (volume) *volume = current.volume;
    return current.session == request.session && current.epoch == request.epoch && current.track == request.track;
}

static bool scan_requested(void *context)
{
    return request_now().session == *(const uint32_t *)context;
}

static void scan_card(uint32_t session, bool *mounted_card)
{
    buffers->catalog.count = 0;
    buffers->catalog.state = MUSIC_CARD_ERROR;
    const esp_err_t mounted = sd_card_acquire();
    *mounted_card = mounted == ESP_OK;
    if (mounted == ESP_OK) {
        if (music_files_scan(&buffers->files, scan_requested, &session)) {
            buffers->catalog.state = MUSIC_READY;
            buffers->catalog.count = buffers->files.count;
            for (unsigned i = 0; i < buffers->catalog.count; ++i) {
                const char *path = buffers->files.paths[i];
                buffers->catalog.ids[i] = music_file_id(path);
                const char *name = strrchr(path, '/') + 1;
                size_t size = strlen(name) - 4;
                if (size >= MUSIC_TITLE_BYTES) {
                    size = MUSIC_TITLE_BYTES - 1;
                    while (((unsigned char)name[size] & 0xc0) == 0x80) --size;
                }
                memcpy(buffers->catalog.titles[i], name, size);
                buffers->catalog.titles[i][size] = 0;
            }
        } else {
            buffers->catalog.count = 0;
        }
    } else {
        ESP_LOGI(TAG, "microSD mount: %s", esp_err_to_name(mounted));
    }
    publish_catalog(session);
}

static bool skip_id3(FILE *file)
{
    uint8_t tag[10];
    if (fread(tag, 1, sizeof(tag), file) != sizeof(tag) || memcmp(tag, "ID3", 3)) {
        return !ferror(file) && fseek(file, 0, SEEK_SET) == 0;
    }
    unsigned size = 0;
    for (unsigned i = 6; i < sizeof(tag); ++i) {
        if (tag[i] & 0x80) return false;
        size = (size << 7) | tag[i];
    }
    if (tag[3] == 4 && (tag[5] & 0x10)) size += 10;
    return fseek(file, (long)size, SEEK_CUR) == 0;
}

static long audio_end(FILE *file)
{
    if (fseek(file, 0, SEEK_END) != 0) return -1;
    long end = ftell(file);
    if (end >= 128) {
        char tag[3];
        if (fseek(file, end - 128, SEEK_SET) != 0 || fread(tag, 1, sizeof(tag), file) != sizeof(tag)) return -1;
        if (!memcmp(tag, "TAG", sizeof(tag))) end -= 128;
    }
    return fseek(file, 0, SEEK_SET) == 0 ? end : -1;
}

static bool open_audio(Request request, MusicOutput *output)
{
    if (output->opened) return true;
    const TickType_t start = xTaskGetTickCount();
    while (playing(request, NULL)) {
        const esp_err_t result = board_audio_start(BOARD_AUDIO_MUSIC, 0);
        if (result == ESP_OK) {
            output->opened = true;
            // Clear a full DMA ring with silence before releasing the startup mute.
            memset(buffers->transition, 0, sizeof(buffers->transition));
            for (unsigned i = 0; i < SILENCE_BLOCKS; i += 2) {
                if (!playing(request, NULL) ||
                    board_audio_write(BOARD_AUDIO_MUSIC, buffers->transition, sizeof(buffers->transition), 0) != ESP_OK) {
                    board_audio_stop(BOARD_AUDIO_MUSIC);
                    output->opened = false;
                    return false;
                }
            }
            vTaskDelay(pdMS_TO_TICKS(30));
            unsigned volume;
            if (!playing(request, &volume) ||
                board_audio_write(BOARD_AUDIO_MUSIC, buffers->transition, sizeof(buffers->transition), volume) != ESP_OK) {
                board_audio_stop(BOARD_AUDIO_MUSIC);
                output->opened = false;
                return false;
            }
            vTaskDelay(pdMS_TO_TICKS(30));
            if (!playing(request, NULL) || board_audio_music_enable() != ESP_OK) {
                board_audio_stop(BOARD_AUDIO_MUSIC);
                output->opened = false;
                return false;
            }
            vTaskDelay(pdMS_TO_TICKS(30));
            return playing(request, NULL);
        }
        if (result != ESP_ERR_TIMEOUT || xTaskGetTickCount() - start >= pdMS_TO_TICKS(3000)) return false;
        vTaskDelay(pdMS_TO_TICKS(30));
    }
    return false;
}

static bool submit_block(MusicOutput *output, unsigned volume, bool track_samples)
{
    output->pending = 0;
    if (board_audio_write(BOARD_AUDIO_MUSIC, buffers->dma, sizeof(buffers->dma), volume) != ESP_OK) {
        return false;
    }
#ifdef CONFIG_JC02_DEBUG_KEYS
    if (track_samples) atomic_fetch_add_explicit(&pcm_frames, WRITE_FRAMES, memory_order_relaxed);
#else
    (void)track_samples;
#endif
    return true;
}

static bool stage_pcm(MusicOutput *output, const int16_t *pcm, unsigned frames, unsigned volume, bool track_samples)
{
    while (frames) {
        const unsigned available = WRITE_FRAMES - output->pending;
        const unsigned count = frames < available ? frames : available;
        memcpy(buffers->dma + 2 * output->pending, pcm, 2 * count * sizeof(*pcm));
        output->pending += count;
        if (output->pending == WRITE_FRAMES && !submit_block(output, volume, track_samples)) return false;
        frames -= count;
        pcm += 2 * count;
    }
    return true;
}

static void finish_track(MusicOutput *output)
{
    if (!output->pending && !output->last[0] && !output->last[1]) return;
    for (unsigned i = 0; i < FADE_FRAMES; ++i) {
        const int gain = (int)(FADE_FRAMES - 1 - i);
        buffers->transition[2 * i] = output->last[0] * gain / (FADE_FRAMES - 1);
        buffers->transition[2 * i + 1] = output->last[1] * gain / (FADE_FRAMES - 1);
    }
    if (stage_pcm(output, buffers->transition, FADE_FRAMES, output->volume, false)) {
        // Flush the partial block and put one full silent block before the next track.
        if (output->pending) {
            memset(buffers->dma + 2 * output->pending, 0, 2 * (WRITE_FRAMES - output->pending) * sizeof(*buffers->dma));
        }
        if (!output->pending || submit_block(output, output->volume, false)) {
            memset(buffers->dma, 0, sizeof(buffers->dma));
            submit_block(output, output->volume, false);
        }
    }
    output->last[0] = output->last[1] = 0;
}

static void close_audio(MusicOutput *output)
{
    if (!output->opened) return;
    // Let the queued fade reach the DAC before muting and closing.
    vTaskDelay(pdMS_TO_TICKS(BOARD_AUDIO_MUSIC_QUEUE_MS + 20));
    board_audio_stop(BOARD_AUDIO_MUSIC);
    *output = (MusicOutput){0};
}

static bool write_pcm(Request request, MusicOutput *output, esp_ae_rate_cvt_handle_t converter,
                      unsigned channels, unsigned frames, unsigned *fade)
{
    int16_t *pcm = buffers->decoded;
    if (converter) {
        uint32_t count = 0;
        if (esp_ae_rate_cvt_get_max_out_sample_num(converter, frames, &count) != ESP_AE_ERR_OK ||
            count > OUTPUT_FRAMES ||
            esp_ae_rate_cvt_process(converter, pcm, frames, buffers->output, &count) != ESP_AE_ERR_OK) return false;
        pcm = buffers->output;
        frames = count;
    } else if (channels == 1) {
        memcpy(buffers->output, pcm, frames * sizeof(*pcm));
        pcm = buffers->output;
    }
    if (channels == 1) {
        for (unsigned i = frames; i > 0; --i) pcm[2 * i - 1] = pcm[2 * i - 2] = pcm[i - 1];
    }
    for (unsigned offset = 0; offset < frames;) {
        unsigned volume;
        if (!playing(request, &volume)) return false;
        const unsigned left = frames - offset;
        const unsigned count = left < WRITE_FRAMES ? left : WRITE_FRAMES;
        int16_t *chunk = pcm + offset * 2;
        for (unsigned i = 0; i < count && *fade < FADE_FRAMES; ++i, ++*fade) {
            const int gain = (int)*fade;
            chunk[2 * i] = chunk[2 * i] * gain / FADE_FRAMES;
            chunk[2 * i + 1] = chunk[2 * i + 1] * gain / FADE_FRAMES;
        }
        if (!stage_pcm(output, chunk, count, volume, true)) {
            return false;
        }
        output->last[0] = chunk[2 * count - 2];
        output->last[1] = chunk[2 * count - 1];
        output->volume = volume;
        offset += count;
    }
    return true;
}

static bool mp3_info_valid(esp_audio_simple_dec_handle_t decoder, uint32_t decoded,
                           esp_audio_simple_dec_info_t *info)
{
    return esp_audio_simple_dec_get_info(decoder, info) == ESP_AUDIO_ERR_OK &&
           info->bits_per_sample == 16 && info->channel >= 1 && info->channel <= 2 &&
           info->sample_rate >= 8000 && info->sample_rate <= BOARD_AUDIO_RADIO_HZ &&
           decoded % (info->channel * sizeof(int16_t)) == 0;
}

esp_err_t music_check_mp3(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (!file) return ESP_FAIL;
    esp_err_t result = ESP_ERR_NOT_SUPPORTED;
    uint8_t *buffer = heap_caps_malloc(INPUT_BYTES + sizeof(buffers->decoded), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    esp_audio_simple_dec_handle_t decoder = NULL;
    esp_audio_simple_dec_cfg_t config = {.dec_type = ESP_AUDIO_SIMPLE_DEC_TYPE_MP3};
    const long end = audio_end(file);
    const long start = end > 0 && skip_id3(file) ? ftell(file) : -1;
    if (!buffer) result = ESP_ERR_NO_MEM;
    else if (start >= 0 && start < end && esp_audio_simple_dec_open(&config, &decoder) == ESP_AUDIO_ERR_OK) {
        long remaining = end - start;
        for (unsigned block = 0; block < 4 && remaining > 0 && result == ESP_ERR_NOT_SUPPORTED; ++block) {
            const size_t length = remaining < INPUT_BYTES ? (size_t)remaining : INPUT_BYTES;
            if (fread(buffer, 1, length, file) != length) break;
            remaining -= length;
            esp_audio_simple_dec_raw_t raw = {.buffer = buffer, .len = length, .eos = remaining == 0};
            while (raw.len) {
                esp_audio_simple_dec_out_t out = {.buffer = buffer + INPUT_BYTES, .len = sizeof(buffers->decoded)};
                raw.consumed = 0;
                if (esp_audio_simple_dec_process(decoder, &raw, &out) != ESP_AUDIO_ERR_OK ||
                    raw.consumed > raw.len || (!raw.consumed && !out.decoded_size)) break;
                if (out.decoded_size) {
                    esp_audio_simple_dec_info_t info;
                    if (mp3_info_valid(decoder, out.decoded_size, &info)) result = ESP_OK;
                    break;
                }
                raw.buffer += raw.consumed;
                raw.len -= raw.consumed;
            }
        }
    }
    if (decoder) esp_audio_simple_dec_close(decoder);
    free(buffer);
    fclose(file);
    return result;
}

static MusicPlayback play_file(Request request, MusicOutput *output)
{
    FILE *file = fopen(buffers->files.paths[request.track], "rb");
    if (!file) return MUSIC_FAILED;
    esp_audio_simple_dec_cfg_t config = {.dec_type = ESP_AUDIO_SIMPLE_DEC_TYPE_MP3};
    esp_audio_simple_dec_handle_t decoder = NULL;
    const long end = audio_end(file);
    const long start = end > 0 && skip_id3(file) ? ftell(file) : -1;
    long remaining = start >= 0 && start < end ? end - start : 0;
    bool ok = remaining > 0 &&
              esp_audio_simple_dec_open(&config, &decoder) == ESP_AUDIO_ERR_OK;
    bool heard = false;
    esp_ae_rate_cvt_handle_t converter = NULL;
    unsigned rate = 0, channels = 0, fade = 0;
    while (ok && remaining > 0 && playing(request, NULL)) {
        const size_t bytes = (size_t)remaining < sizeof(buffers->input) ? (size_t)remaining : sizeof(buffers->input);
        if (fread(buffers->input, 1, bytes, file) != bytes) { ok = false; break; }
        remaining -= (long)bytes;
        esp_audio_simple_dec_raw_t raw = {.buffer = buffers->input, .len = bytes, .eos = remaining == 0};
        while (raw.len && ok && playing(request, NULL)) {
            esp_audio_simple_dec_out_t out = {.buffer = (uint8_t *)buffers->decoded, .len = sizeof(buffers->decoded)};
            raw.consumed = 0;
            const esp_audio_err_t decoded = esp_audio_simple_dec_process(decoder, &raw, &out);
            if (decoded != ESP_AUDIO_ERR_OK || raw.consumed > raw.len || (!raw.consumed && !out.decoded_size)) {
                ESP_LOGW(TAG, "MP3 decode failed (%d)", decoded);
                ok = false;
                break;
            }
            raw.buffer += raw.consumed;
            raw.len -= raw.consumed;
            if (!out.decoded_size) continue;
            esp_audio_simple_dec_info_t info;
            if (!mp3_info_valid(decoder, out.decoded_size, &info)) {
                ok = false;
                break;
            }
            if (rate != info.sample_rate || channels != info.channel) {
                if (converter) esp_ae_rate_cvt_close(converter);
                converter = NULL;
                rate = info.sample_rate;
                channels = info.channel;
                if (rate != BOARD_AUDIO_RADIO_HZ) {
                    esp_ae_rate_cvt_cfg_t cfg = {.src_rate = rate, .dest_rate = BOARD_AUDIO_RADIO_HZ,
                        .channel = channels, .bits_per_sample = 16, .complexity = 2,
                        .perf_type = ESP_AE_RATE_CVT_PERF_TYPE_SPEED};
                    ok = esp_ae_rate_cvt_open(&cfg, &converter) == ESP_AE_ERR_OK;
                }
            }
            if (ok) ok = open_audio(request, output);
            if (ok) ok = write_pcm(request, output, converter, channels,
                                   out.decoded_size / (channels * sizeof(int16_t)), &fade);
            if (ok && !heard) {
                heard = true;
                publish_playback(request, MUSIC_PLAYING);
                ESP_LOGI(TAG, "MP3 playing: %u Hz, %u channel(s)", rate, channels);
            }
        }
    }
    finish_track(output);
    if (converter) esp_ae_rate_cvt_close(converter);
    if (decoder) esp_audio_simple_dec_close(decoder);
    fclose(file);
    if (!playing(request, NULL)) return MUSIC_STOPPED;
    return ok && heard && remaining == 0 ? MUSIC_FINISHED : MUSIC_FAILED;
}

static void music_worker(void *context)
{
    bool mounted = false;
    MusicOutput output = {0};
    uint32_t session = 0, handled_epoch = 0;
    for (;;) {
        Request request = request_now();
        if (request.session != session) {
            close_audio(&output);
            if (mounted) {
                sd_card_release();
                mounted = false;
            }
            session = request.session;
            if (session) scan_card(session, &mounted);
            continue;
        }
        if (session && request.track >= 0 && request.epoch != handled_epoch &&
            (unsigned)request.track < buffers->catalog.count) {
            handled_epoch = request.epoch;
#ifdef CONFIG_JC02_DEBUG_KEYS
            atomic_store_explicit(&pcm_frames, 0, memory_order_relaxed);
#endif
            publish_playback(request, play_file(request, &output));
            continue;
        }
        // At end of track, the UI will request the next epoch or send a stop.
        // Keep the output open between consecutive tracks as during a manual switch.
        if (!session || request.track < 0 || (unsigned)request.track >= buffers->catalog.count) close_audio(&output);
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
}

esp_err_t music_init(void)
{
    if (esp_mp3_dec_register() != ESP_AUDIO_ERR_OK) return ESP_FAIL;
    buffers = heap_caps_calloc(1, sizeof(*buffers), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buffers) return ESP_ERR_NO_MEM;
    if (xTaskCreate(music_worker, "music", 8192, NULL, 4, &worker) == pdPASS) return ESP_OK;
    free(buffers);
    return ESP_ERR_NO_MEM;
}
