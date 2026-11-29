#include "radio.h"

#include <limits.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio.h"
#include "esp_aac_dec.h"
#include "esp_crt_bundle.h"
#include "esp_audio_simple_dec.h"
#include "esp_audio_simple_dec_default.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "radio_hls.h"

enum { SEGMENT_CAPACITY = 512 * 1024, BUFFER_COUNT = 3, PCM_CAPACITY = 16384 };
enum { PLAY_BIT = 1, STATUS_BITS = 3, EPOCH_MASK = UINT32_MAX >> STATUS_BITS };
static portMUX_TYPE request_lock = portMUX_INITIALIZER_UNLOCKED;
static RadioStation requested_station;
static char *live_playlist;
static const char *const TAG = "jc02-radio";
static QueueHandle_t free_segments, ready_segments;
static TaskHandle_t fetch_worker;
static uint8_t *pcm;
static bool initialized;
static atomic_uint requested, output_state, level, failed_fetch;

typedef struct {
    uint8_t *data;
    int size;
    unsigned long sequence;
    uint32_t request;
} Segment;

static bool active(uint32_t request)
{
    return (request & PLAY_BIT) && atomic_load(&requested) == request;
}

static bool station_for(uint32_t request, RadioStation *station)
{
    portENTER_CRITICAL(&request_lock);
    const bool current = active(request);
    if (current) *station = requested_station;
    portEXIT_CRITICAL(&request_lock);
    return current;
}

static void publish(uint32_t request, UiRadio state)
{
    if (active(request)) atomic_store(&output_state, ((request >> 1) << STATUS_BITS) | state);
}

void radio_request(uint32_t epoch, const RadioStation *station, bool play, unsigned volume)
{
    if (!initialized) return;
    atomic_store(&level, volume);
    const uint32_t next = ((epoch & EPOCH_MASK) << 1) | (play && station ? PLAY_BIT : 0);
    if (atomic_load(&requested) == next) return;
    portENTER_CRITICAL(&request_lock);
    if (next & PLAY_BIT) requested_station = *station;
    atomic_store(&requested, next);
    portEXIT_CRITICAL(&request_lock);
    xTaskNotifyGive(fetch_worker);
}

UiRadio radio_feedback(uint32_t epoch)
{
    if (!initialized) return RADIO_FAILED;
    uint32_t feedback = atomic_load(&output_state);
    const uint32_t state_mask = (1u << STATUS_BITS) - 1;
    return (feedback >> STATUS_BITS) == (epoch & EPOCH_MASK)
           ? (UiRadio)(feedback & state_mask) : RADIO_CONNECTING;
}

static int fetch(const char *url, uint8_t *buffer, int capacity, uint32_t request, bool prefix)
{
    const esp_http_client_config_t config = {.url = url, .timeout_ms = request ? 4000 : 1800,
                                              .buffer_size = 4096, .crt_bundle_attach = esp_crt_bundle_attach};
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) return -1;
    int size = -1;
    if (esp_http_client_open(client, 0) == ESP_OK) {
        esp_http_client_fetch_headers(client);
        if (esp_http_client_get_status_code(client) == 200) {
            int count = 0;
            const int64_t deadline = esp_timer_get_time() + (request ? 12000000 : 2200000);
            while (count < capacity && (!request || active(request)) && esp_timer_get_time() < deadline) {
                if (count > 0 && esp_http_client_is_complete_data_received(client)) break;
                int bytes = esp_http_client_read(client, (char *)buffer + count, capacity - count);
                if (bytes <= 0) break;
                count += bytes;
            }
            if (count && (prefix || esp_http_client_is_complete_data_received(client))) size = count;
        } else if (request && active(request)) {
            ESP_LOGW(TAG, "Live HTTP status %d", esp_http_client_get_status_code(client));
        }
    }
    esp_http_client_cleanup(client);
    return size;
}

RadioProbe radio_probe(const char *url)
{
    if (!radio_url_valid(url)) return RADIO_PROBE_UNSUPPORTED;
    char *buffer = malloc(RADIO_HLS_BYTES);
    if (!buffer) return RADIO_PROBE_UNREACHABLE;
    RadioProbe result = RADIO_PROBE_UNREACHABLE;
    const int size = fetch(url, (uint8_t *)buffer, RADIO_HLS_BYTES - 1, 0, true);
    if (size > 0) {
        RadioHlsPlaylist playlist;
        char segment[RADIO_URL_BYTES];
        buffer[size] = 0;
        if (size == RADIO_HLS_BYTES - 1 || !radio_hls_parse(buffer, &playlist) ||
            !radio_hls_url(url, playlist.uris[playlist.count - 1], segment)) {
            result = RADIO_PROBE_UNSUPPORTED;
        } else {
            const int received = fetch(segment, (uint8_t *)buffer, 188 * 3, 0, true);
            if (received > 0) {
                result = received >= 188 * 2 + 1 && buffer[0] == 0x47 && buffer[188] == 0x47 &&
                         buffer[188 * 2] == 0x47 ? RADIO_PROBE_OK : RADIO_PROBE_UNSUPPORTED;
            }
        }
    }
    free(buffer);
    return result;
}

static void fetch_live(void *arg)
{
    RadioStation station;
    unsigned long next = 0;
    uint32_t previous = 0;
    unsigned failures = 0;
    for (;;) {
        const uint32_t request = atomic_load(&requested);
        if (!active(request)) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        if (request != previous) {
            if (!station_for(request, &station)) continue;
            next = ULONG_MAX;
            failures = 0;
            previous = request;
        }
        RadioHlsPlaylist playlist;
        char url[RADIO_URL_BYTES];
        bool failed = false;
        const int size = fetch(station.url, (uint8_t *)live_playlist, RADIO_HLS_BYTES - 1, request, false);
        if (size > 0) live_playlist[size] = 0;
        if (size <= 0 || !radio_hls_parse(live_playlist, &playlist)) {
            failed = true;
        } else {
            const unsigned long end = playlist.first + playlist.count;
            if (next < playlist.first || next > end) next = playlist.count > 1 ? end - 2 : end - 1;
            while (next < end && active(request)) {
                if (!radio_hls_url(station.url, playlist.uris[next - playlist.first], url)) {
                    failed = true;
                    break;
                }
                Segment segment;
                if (xQueueReceive(free_segments, &segment, pdMS_TO_TICKS(100)) != pdTRUE) continue;
                int bytes = active(request) ? fetch(url, segment.data, SEGMENT_CAPACITY, request, false) : -1;
                if (bytes <= 0 || !active(request)) {
                    xQueueSend(free_segments, &segment, 0);
                    failed = true;
                    break;
                }
                segment.size = bytes;
                segment.sequence = next++;
                segment.request = request;
                xQueueSend(ready_segments, &segment, 0);
            }
        }
        if (active(request)) {
            failures = failed ? failures + 1 : 0;
            atomic_store(&failed_fetch, failures >= 3 ? request : 0);
            if (failures == 3) ESP_LOGW(TAG, "%s source temporarily unavailable; retrying", station.name);
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(failures >= 3 ? 2500 : 750));
        }
    }
}

static size_t play_segment(Segment segment, const char *name)
{
    esp_audio_simple_dec_cfg_t config = {.dec_type = ESP_AUDIO_SIMPLE_DEC_TYPE_TS};
    esp_audio_simple_dec_handle_t decoder;
    if (esp_audio_simple_dec_open(&config, &decoder) != ESP_AUDIO_ERR_OK) return 0;
    esp_audio_simple_dec_raw_t input = {.buffer = segment.data, .len = segment.size, .eos = true};
    size_t played = 0;
    while (input.len && active(segment.request)) {
        esp_audio_simple_dec_out_t out = {.buffer = pcm, .len = PCM_CAPACITY};
        esp_audio_err_t result = esp_audio_simple_dec_process(decoder, &input, &out);
        if (result != ESP_AUDIO_ERR_OK || (!input.consumed && !out.decoded_size) || input.consumed > input.len) {
            ESP_LOGW(TAG, "TS #%lu decoder stopped (%d)", segment.sequence, result);
            break;
        }
        if (out.decoded_size) {
            if (!played) {
                esp_audio_simple_dec_info_t info;
                if (esp_audio_simple_dec_get_info(decoder, &info) != ESP_AUDIO_ERR_OK ||
                    info.sample_rate != BOARD_AUDIO_RADIO_HZ || info.channel != 2 || info.bits_per_sample != 16) {
                    ESP_LOGW(TAG, "Unexpected live PCM format");
                    break;
                }
            }
            const unsigned volume = atomic_load(&level);
            if (!active(segment.request) ||
                board_audio_write(BOARD_AUDIO_RADIO, out.buffer, out.decoded_size, volume) != ESP_OK) break;
            if (!played) {
                publish(segment.request, RADIO_ONLINE);
                ESP_LOGI(TAG, "%s TS #%lu started, 48 kHz stereo, volume %u%%",
                         name, segment.sequence, volume);
            }
            played += out.decoded_size;
        }
        input.buffer += input.consumed;
        input.len -= input.consumed;
    }
    esp_audio_simple_dec_close(decoder);
    return played;
}

static void output_live(void *arg)
{
    bool hardware_failed = false, opened = false, heard = false;
    uint32_t session = 0;
    RadioStation station = {0};
    int64_t last_pcm = 0;
    for (;;) {
        Segment segment;
        bool have_segment = xQueueReceive(ready_segments, &segment, pdMS_TO_TICKS(60)) == pdTRUE;
        uint32_t request = atomic_load(&requested);
        if (request != session) {
            if (opened) {
                board_audio_stop(BOARD_AUDIO_RADIO);
                ESP_LOGI(TAG, "%s live output stopped", station.name);
            }
            hardware_failed = opened = heard = false;
            session = request;
            if (!station_for(session, &station)) station.name[0] = 0;
        }
        if (!have_segment) {
            if (hardware_failed || atomic_load(&failed_fetch) == session) publish(session, RADIO_FAILED);
            else if (heard && esp_timer_get_time() - last_pcm > 350000) publish(session, RADIO_BUFFERING);
            continue;
        }
        if (segment.request == session && active(session) && !hardware_failed) {
            if (!opened) {
                const esp_err_t result = board_audio_start(BOARD_AUDIO_RADIO, atomic_load(&level));
                opened = result == ESP_OK;
                hardware_failed = !opened && result != ESP_ERR_TIMEOUT;
                if (hardware_failed) ESP_LOGW(TAG, "Audio start failed: %s", esp_err_to_name(result));
            }
            if (opened) {
                size_t bytes = play_segment(segment, station.name);
                if (bytes) {
                    heard = true;
                    last_pcm = esp_timer_get_time();
                    ESP_LOGI(TAG, "%s TS #%lu: %u PCM bytes at 48 kHz stereo",
                             station.name, segment.sequence, (unsigned)bytes);
                } else publish(session, RADIO_FAILED);
            } else if (hardware_failed) publish(session, RADIO_FAILED);
        }
        xQueueSend(free_segments, &segment, 0);
    }
}

esp_err_t radio_init(void)
{
    Segment buffers[BUFFER_COUNT] = {0};
    if (esp_aac_dec_register() != ESP_AUDIO_ERR_OK ||
        esp_audio_simple_dec_register_default() != ESP_AUDIO_ERR_OK) return ESP_FAIL;
    free_segments = xQueueCreate(BUFFER_COUNT, sizeof(Segment));
    ready_segments = xQueueCreate(BUFFER_COUNT, sizeof(Segment));
    pcm = malloc(PCM_CAPACITY);
    live_playlist = heap_caps_malloc(RADIO_HLS_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!free_segments || !ready_segments || !pcm || !live_playlist) goto failed;
    for (unsigned i = 0; i < BUFFER_COUNT; ++i) {
        buffers[i].data = heap_caps_malloc(SEGMENT_CAPACITY, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!buffers[i].data) goto failed;
        xQueueSend(free_segments, &buffers[i], 0);
    }
    if (xTaskCreate(fetch_live, "hls", 9216, NULL, 5, &fetch_worker) != pdPASS ||
        xTaskCreate(output_live, "radio-audio", 8192, NULL, 5, NULL) != pdPASS) goto failed;
    initialized = true;
    return ESP_OK;

failed:
    if (fetch_worker) vTaskDelete(fetch_worker);
    if (free_segments) vQueueDelete(free_segments);
    if (ready_segments) vQueueDelete(ready_segments);
    for (unsigned i = 0; i < BUFFER_COUNT; ++i) free(buffers[i].data);
    free(pcm);
    free(live_playlist);
    return ESP_ERR_NO_MEM;
}
