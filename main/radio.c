#include "radio.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "esp_aac_dec.h"
#include "esp_audio_simple_dec.h"
#include "esp_audio_simple_dec_default.h"
#include "esp_check.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

enum { SEGMENT_CAPACITY = 512 * 1024, BUFFER_COUNT = 3, PCM_CAPACITY = 16384 };
enum { PLAY_BIT = 1, STATION_SHIFT = 1, STATION_MASK = 3, EPOCH_SHIFT = 3, STATUS_BITS = 3 };
_Static_assert(UI_STATION_COUNT <= STATION_MASK + 1, "Radio requests reserve two station bits");
static const char *const station_sources[UI_STATION_COUNT] = {
    [STATION_ECONOMY] = "http://ngcdn002.cnr.cn/live/jjzs/",
    [STATION_CHINA] = "http://ngcdn001.cnr.cn/live/zgzs/",
    [STATION_MUSIC] = "http://ngcdn002.cnr.cn/live/yyzs/",
};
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

static UiStation station_of(uint32_t request)
{
    return (UiStation)((request >> STATION_SHIFT) & STATION_MASK);
}

static void publish(uint32_t request, UiRadio state)
{
    if (active(request)) atomic_store(&output_state, ((request >> EPOCH_SHIFT) << STATUS_BITS) | state);
}

void radio_request(uint32_t epoch, UiStation station, bool play, unsigned volume)
{
    if (!initialized || (unsigned)station >= UI_STATION_COUNT) return;
    atomic_store(&level, volume);
    const uint32_t next = (epoch << EPOCH_SHIFT) | ((uint32_t)station << STATION_SHIFT) | (play ? PLAY_BIT : 0);
    if (atomic_exchange(&requested, next) != next) xTaskNotifyGive(fetch_worker);
}

UiRadio radio_feedback(uint32_t epoch)
{
    if (!initialized) return RADIO_FAILED;
    uint32_t feedback = atomic_load(&output_state);
    const uint32_t state_mask = (1u << STATUS_BITS) - 1;
    return (feedback >> STATUS_BITS) == (epoch & (UINT32_MAX >> EPOCH_SHIFT))
           ? (UiRadio)(feedback & state_mask) : RADIO_CONNECTING;
}

static esp_err_t create_speaker(esp_codec_dev_handle_t *speaker)
{
    i2c_master_bus_handle_t bus;
    const i2c_master_bus_config_t i2c = {
        .i2c_port = I2C_NUM_0, .sda_io_num = 1, .scl_io_num = 2,
        .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&i2c, &bus), TAG, "ES8311 I2C");
    i2s_chan_handle_t tx;
    i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    channel.auto_clear = true;
    ESP_RETURN_ON_ERROR(i2s_new_channel(&channel, &tx, NULL), TAG, "speaker I2S");
    const i2s_std_config_t standard = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(48000),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {.mclk = 38, .bclk = 14, .ws = 13, .dout = 12, .din = I2S_GPIO_UNUSED},
    };
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(tx, &standard), TAG, "speaker I2S format");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(tx), TAG, "speaker I2S enable");

    audio_codec_i2c_cfg_t control = {.port = I2C_NUM_0, .addr = ES8311_CODEC_DEFAULT_ADDR, .bus_handle = bus};
    audio_codec_i2s_cfg_t data = {.port = I2S_NUM_0, .tx_handle = tx};
    es8311_codec_cfg_t codec = {
        .ctrl_if = audio_codec_new_i2c_ctrl(&control), .gpio_if = audio_codec_new_gpio(),
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC, .pa_pin = 42, .use_mclk = true,
        .hw_gain = {.pa_voltage = 5.0, .codec_dac_voltage = 3.3},
    };
    ESP_RETURN_ON_FALSE(codec.ctrl_if && codec.gpio_if, ESP_ERR_NO_MEM, TAG, "codec control");
    esp_codec_dev_cfg_t output = {
        .dev_type = ESP_CODEC_DEV_TYPE_OUT, .codec_if = es8311_codec_new(&codec),
        .data_if = audio_codec_new_i2s_data(&data),
    };
    ESP_RETURN_ON_FALSE(output.codec_if && output.data_if, ESP_ERR_NO_MEM, TAG, "codec output");
    *speaker = esp_codec_dev_new(&output);
    return *speaker ? ESP_OK : ESP_ERR_NO_MEM;
}

static int fetch(const char *url, uint8_t *buffer, int capacity, uint32_t request)
{
    const esp_http_client_config_t config = {.url = url, .timeout_ms = 4000, .buffer_size = 4096};
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) return -1;
    int size = -1;
    if (esp_http_client_open(client, 0) == ESP_OK) {
        esp_http_client_fetch_headers(client);
        if (esp_http_client_get_status_code(client) == 200) {
            int count = 0;
            const int64_t deadline = esp_timer_get_time() + 12000000;
            while (count < capacity && active(request) && esp_timer_get_time() < deadline) {
                if (count > 0 && esp_http_client_is_complete_data_received(client)) break;
                int bytes = esp_http_client_read(client, (char *)buffer + count, capacity - count);
                if (bytes <= 0) break;
                count += bytes;
            }
            if (count && esp_http_client_is_complete_data_received(client)) size = count;
        } else if (active(request)) {
            ESP_LOGW(TAG, "%s HTTP status %d", ui_stations[station_of(request)], esp_http_client_get_status_code(client));
        }
    }
    esp_http_client_cleanup(client);
    return size;
}

static bool playlist_range(char *playlist, unsigned long *first, unsigned long *last)
{
    bool found = false;
    char *save;
    for (char *line = strtok_r(playlist, "\r\n", &save); line; line = strtok_r(NULL, "\r\n", &save)) {
        if (*line < '0' || *line > '9') continue;
        char *end;
        unsigned long sequence = strtoul(line, &end, 10);
        if (strcmp(end, ".ts")) continue;
        if (!found) *first = sequence;
        *last = sequence;
        found = true;
    }
    return found && *first <= *last;
}

static void fetch_live(void *arg)
{
    char playlist[2048];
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
            next = 0;
            failures = 0;
            previous = request;
        }
        const UiStation station = station_of(request);
        const char *base = station_sources[station];
        char url[100];
        snprintf(url, sizeof(url), "%sindex.m3u8", base);
        bool failed = false;
        int size = fetch(url, (uint8_t *)playlist, sizeof(playlist) - 1, request);
        unsigned long first = 0, last = 0;
        if (size > 0) playlist[size] = 0;
        if (size <= 0 || !playlist_range(playlist, &first, &last)) {
            failed = true;
        } else {
            if (next < first || next > last + 1) next = last > first ? last - 1 : first;
            while (next <= last && active(request)) {
                Segment segment;
                if (xQueueReceive(free_segments, &segment, pdMS_TO_TICKS(100)) != pdTRUE) continue;
                snprintf(url, sizeof(url), "%s%lu.ts", base, next);
                int bytes = active(request) ? fetch(url, segment.data, SEGMENT_CAPACITY, request) : -1;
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
            if (failures == 3) ESP_LOGW(TAG, "%s source temporarily unavailable; retrying", ui_stations[station]);
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(failures >= 3 ? 2500 : 750));
        }
    }
}

static bool apply_volume(esp_codec_dev_handle_t speaker, unsigned *volume)
{
    const unsigned target = atomic_load(&level);
    if (target == *volume) return true;
    if (esp_codec_dev_set_out_vol(speaker, target) != ESP_CODEC_DEV_OK ||
        esp_codec_dev_set_out_mute(speaker, target == 0) != ESP_CODEC_DEV_OK) return false;
    *volume = target;
    ESP_LOGI(TAG, "ES8311 output volume %u%%", target);
    return true;
}

static size_t play_segment(Segment segment, esp_codec_dev_handle_t speaker, unsigned *volume)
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
                    info.sample_rate != 48000 || info.channel != 2 || info.bits_per_sample != 16) {
                    ESP_LOGW(TAG, "Unexpected live PCM format");
                    break;
                }
            }
            if (!active(segment.request) || !apply_volume(speaker, volume) ||
                esp_codec_dev_write(speaker, out.buffer, out.decoded_size) != ESP_CODEC_DEV_OK) break;
            if (!played) {
                publish(segment.request, RADIO_ONLINE);
                ESP_LOGI(TAG, "%s TS #%lu started, 48 kHz stereo, volume %u%%",
                         ui_stations[station_of(segment.request)], segment.sequence, *volume);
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
    esp_codec_dev_handle_t speaker = NULL;
    bool hardware_failed = false, opened = false, heard = false;
    uint32_t session = 0;
    unsigned volume = 101;
    int64_t last_pcm = 0;
    for (;;) {
        Segment segment;
        bool have_segment = xQueueReceive(ready_segments, &segment, pdMS_TO_TICKS(60)) == pdTRUE;
        uint32_t request = atomic_load(&requested);
        if (request != session) {
            if (opened) {
                esp_codec_dev_set_out_mute(speaker, true);
                esp_codec_dev_close(speaker);
                ESP_LOGI(TAG, "%s live output stopped", ui_stations[station_of(session)]);
            }
            opened = heard = false;
            session = request;
            volume = 101;
        }
        if (!have_segment) {
            if (hardware_failed || atomic_load(&failed_fetch) == session) publish(session, RADIO_FAILED);
            else if (heard && esp_timer_get_time() - last_pcm > 350000) publish(session, RADIO_BUFFERING);
            continue;
        }
        if (segment.request == session && active(session) && !hardware_failed) {
            if (!speaker) hardware_failed = create_speaker(&speaker) != ESP_OK;
            if (!hardware_failed && !opened) {
                esp_codec_dev_sample_info_t sample = {.sample_rate = 48000, .channel = 2, .bits_per_sample = 16};
                opened = esp_codec_dev_open(speaker, &sample) == ESP_CODEC_DEV_OK;
                hardware_failed = !opened;
            }
            if (!hardware_failed) {
                size_t bytes = play_segment(segment, speaker, &volume);
                if (bytes) {
                    heard = true;
                    last_pcm = esp_timer_get_time();
                    ESP_LOGI(TAG, "%s TS #%lu: %u PCM bytes at 48 kHz stereo",
                             ui_stations[station_of(session)], segment.sequence, (unsigned)bytes);
                } else publish(session, RADIO_FAILED);
            } else publish(session, RADIO_FAILED);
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
    if (!free_segments || !ready_segments || !pcm) goto failed;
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
    return ESP_ERR_NO_MEM;
}
