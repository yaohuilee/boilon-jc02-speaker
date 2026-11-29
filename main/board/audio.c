#include "audio.h"

#include <limits.h>
#include <stdbool.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "esp_check.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_attr.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *const TAG = "jc02-audio";
static StaticSemaphore_t tx_lock_storage, rx_lock_storage;
static SemaphoreHandle_t tx_lock, rx_lock;
enum { VOICE_DMA_DESCRIPTORS = 6, VOICE_DMA_FRAMES = 240 };
enum { MUSIC_DMA_FRAMES = BOARD_AUDIO_RADIO_HZ / 100, MUSIC_DMA_DESCRIPTORS = BOARD_AUDIO_MUSIC_QUEUE_MS / 10 };
static const gpio_num_t amplifier = GPIO_NUM_42;
static StaticSemaphore_t voice_drain_storage;
static SemaphoreHandle_t voice_drain;
static portMUX_TYPE voice_drain_lock = portMUX_INITIALIZER_UNLOCKED;
static unsigned voice_drain_remaining;
/* Lifecycle changes take both locks in TX/RX order. PCM can move in both directions at once. */
static BoardAudioClient owner, configured;
static unsigned output_volume;
static i2c_master_bus_handle_t bus;
static i2s_chan_handle_t tx, rx;
static const audio_codec_ctrl_if_t *control;
static const audio_codec_gpio_if_t *gpio;
static const audio_codec_if_t *codec;
static const audio_codec_data_if_t *data;
static esp_codec_dev_handle_t device;

void board_audio_init(void)
{
    tx_lock = xSemaphoreCreateMutexStatic(&tx_lock_storage);
    rx_lock = xSemaphoreCreateMutexStatic(&rx_lock_storage);
    voice_drain = xSemaphoreCreateBinaryStatic(&voice_drain_storage);
}

static bool IRAM_ATTR voice_dma_sent(i2s_chan_handle_t channel, i2s_event_data_t *event, void *context)
{
    portENTER_CRITICAL_ISR(&voice_drain_lock);
    const bool complete = voice_drain_remaining && --voice_drain_remaining == 0;
    portEXIT_CRITICAL_ISR(&voice_drain_lock);
    BaseType_t wake = pdFALSE;
    if (complete) xSemaphoreGiveFromISR(voice_drain, &wake);
    return wake == pdTRUE;
}

static void clear_profile(void)
{
    if (device) esp_codec_dev_delete(device);
    if (data) audio_codec_delete_data_if(data);
    if (codec) audio_codec_delete_codec_if(codec);
    if (gpio) audio_codec_delete_gpio_if(gpio);
    if (control) audio_codec_delete_ctrl_if(control);
    if (rx) {
        i2s_channel_disable(rx);
        i2s_del_channel(rx);
    }
    if (tx) {
        i2s_channel_disable(tx);
        i2s_del_channel(tx);
    }
    if (bus) i2c_del_master_bus(bus);
    device = NULL;
    data = NULL;
    codec = NULL;
    gpio = NULL;
    control = NULL;
    rx = tx = NULL;
    bus = NULL;
    configured = BOARD_AUDIO_NONE;
}

static esp_err_t configure_profile(BoardAudioClient client)
{
    const bool voice = client == BOARD_AUDIO_VOICE;
    const bool music = client == BOARD_AUDIO_MUSIC;
    if (music) {
        ESP_RETURN_ON_ERROR(gpio_set_level(amplifier, 0), TAG, "Music amplifier off");
        ESP_RETURN_ON_ERROR(gpio_set_direction(amplifier, GPIO_MODE_OUTPUT), TAG, "Music amplifier GPIO");
    }
    const i2c_master_bus_config_t i2c = {
        .i2c_port = I2C_NUM_0, .sda_io_num = GPIO_NUM_1, .scl_io_num = GPIO_NUM_2,
        .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&i2c, &bus), TAG, "ES8311 I2C");

    i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    channel.auto_clear_after_cb = true;
    if (voice) {
        channel.dma_desc_num = VOICE_DMA_DESCRIPTORS;
        channel.dma_frame_num = VOICE_DMA_FRAMES;
    } else if (music) {
        channel.dma_desc_num = MUSIC_DMA_DESCRIPTORS;
        channel.dma_frame_num = MUSIC_DMA_FRAMES;
    }
    ESP_RETURN_ON_ERROR(i2s_new_channel(&channel, &tx, voice ? &rx : NULL), TAG, "I2S channels");
    const i2s_std_config_t standard = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(voice ? BOARD_AUDIO_VOICE_HZ : BOARD_AUDIO_RADIO_HZ),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {.mclk = GPIO_NUM_38, .bclk = GPIO_NUM_14, .ws = GPIO_NUM_13,
                     .dout = GPIO_NUM_12, .din = voice ? GPIO_NUM_11 : I2S_GPIO_UNUSED},
    };
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(tx, &standard), TAG, "I2S TX format");
    if (voice) {
        ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(rx, &standard), TAG, "I2S RX format");
        const i2s_event_callbacks_t events = {.on_sent = voice_dma_sent};
        ESP_RETURN_ON_ERROR(i2s_channel_register_event_callback(tx, &events, NULL), TAG, "I2S voice sent callback");
    }
    ESP_RETURN_ON_ERROR(i2s_channel_enable(tx), TAG, "I2S TX enable");
    if (voice) ESP_RETURN_ON_ERROR(i2s_channel_enable(rx), TAG, "I2S RX enable");

    audio_codec_i2c_cfg_t i2c_codec = {
        .port = I2C_NUM_0, .addr = ES8311_CODEC_DEFAULT_ADDR, .bus_handle = bus,
    };
    audio_codec_i2s_cfg_t i2s_codec = {.port = I2S_NUM_0, .tx_handle = tx, .rx_handle = rx};
    control = audio_codec_new_i2c_ctrl(&i2c_codec);
    gpio = audio_codec_new_gpio();
    ESP_RETURN_ON_FALSE(control && gpio, ESP_FAIL, TAG, "ES8311 control interface");
    if (voice) {
        /* Use the reset sequence from the upstream jiuchuan-s3 duplex setup. */
        uint8_t reset = 0x1f;
        ESP_RETURN_ON_FALSE(control->write_reg(control, 0x00, 1, &reset, 1) == ESP_CODEC_DEV_OK,
                            ESP_FAIL, TAG, "ES8311 voice reset");
        esp_rom_delay_us(5000);
    }
    es8311_codec_cfg_t config = {
        .ctrl_if = control, .gpio_if = gpio,
        .codec_mode = voice ? ESP_CODEC_DEV_WORK_MODE_BOTH : ESP_CODEC_DEV_WORK_MODE_DAC,
        .pa_pin = music ? -1 : amplifier, .use_mclk = true,
        .hw_gain = {.pa_voltage = 5.0, .codec_dac_voltage = 3.3},
    };
    codec = es8311_codec_new(&config);
    data = audio_codec_new_i2s_data(&i2s_codec);
    ESP_RETURN_ON_FALSE(codec && data, ESP_FAIL, TAG, "ES8311 codec interface");
    esp_codec_dev_cfg_t dev = {
        .dev_type = voice ? ESP_CODEC_DEV_TYPE_IN_OUT : ESP_CODEC_DEV_TYPE_OUT,
        .codec_if = codec, .data_if = data,
    };
    device = esp_codec_dev_new(&dev);
    if (!device) return ESP_ERR_NO_MEM;
    configured = client;
    return ESP_OK;
}

static esp_err_t set_volume(unsigned volume)
{
    if (output_volume == volume) return ESP_OK;
    if (esp_codec_dev_set_out_vol(device, volume) != ESP_CODEC_DEV_OK ||
        esp_codec_dev_set_out_mute(device, volume == 0) != ESP_CODEC_DEV_OK) return ESP_FAIL;
    output_volume = volume;
    ESP_LOGI(TAG, "ES8311 output volume %u%%", volume);
    return ESP_OK;
}

static esp_err_t open_device(BoardAudioClient client, unsigned volume)
{
    if (configured != client) {
        clear_profile();
        ESP_RETURN_ON_ERROR(configure_profile(client), TAG, "ES8311 profile");
    }
    const bool voice = client == BOARD_AUDIO_VOICE;
    esp_codec_dev_sample_info_t sample = {
        .sample_rate = voice ? BOARD_AUDIO_VOICE_HZ : BOARD_AUDIO_RADIO_HZ,
        .channel = voice ? 1 : 2, .bits_per_sample = 16,
    };
    ESP_RETURN_ON_FALSE(esp_codec_dev_open(device, &sample) == ESP_CODEC_DEV_OK,
                        ESP_FAIL, TAG, "ES8311 open");
    if (voice) {
        ESP_RETURN_ON_FALSE(esp_codec_dev_set_in_gain(device, 30) == ESP_CODEC_DEV_OK,
                            ESP_FAIL, TAG, "ES8311 microphone gain");
    }
    output_volume = UINT_MAX;
    return set_volume(volume);
}

esp_err_t board_audio_start(BoardAudioClient client, unsigned volume)
{
    if ((client < BOARD_AUDIO_RADIO || client > BOARD_AUDIO_MUSIC) ||
        volume > 100) {
        return ESP_ERR_INVALID_ARG;
    }
    if (xSemaphoreTake(tx_lock, 0) != pdTRUE) return ESP_ERR_TIMEOUT;
    if (owner != BOARD_AUDIO_NONE) {
        xSemaphoreGive(tx_lock);
        return ESP_ERR_TIMEOUT;
    }
    xSemaphoreTake(rx_lock, portMAX_DELAY);
    const BoardAudioClient profile = client == BOARD_AUDIO_VOICE || client == BOARD_AUDIO_MUSIC
                                     ? client : BOARD_AUDIO_RADIO;
    esp_err_t result = open_device(profile, volume);
    if (result == ESP_OK) {
        owner = client;
    } else {
        clear_profile();
        if (result == ESP_ERR_TIMEOUT) result = ESP_FAIL;
    }
    xSemaphoreGive(rx_lock);
    xSemaphoreGive(tx_lock);
    return result;
}

void board_audio_stop(BoardAudioClient client)
{
    xSemaphoreTake(tx_lock, portMAX_DELAY);
    if (client != BOARD_AUDIO_NONE && owner == client) {
        xSemaphoreTake(rx_lock, portMAX_DELAY);
        esp_codec_dev_set_out_mute(device, true);
        if (client == BOARD_AUDIO_MUSIC) gpio_set_level(amplifier, 0);
        esp_codec_dev_close(device);
        owner = BOARD_AUDIO_NONE;
        xSemaphoreGive(rx_lock);
    }
    xSemaphoreGive(tx_lock);
}

esp_err_t board_audio_music_enable(void)
{
    xSemaphoreTake(tx_lock, portMAX_DELAY);
    const esp_err_t result = owner == BOARD_AUDIO_MUSIC
                             ? gpio_set_level(amplifier, 1) : ESP_ERR_INVALID_STATE;
    xSemaphoreGive(tx_lock);
    return result;
}

esp_err_t board_audio_write(BoardAudioClient client, void *pcm, size_t bytes, unsigned volume)
{
    const size_t frame_bytes = (client == BOARD_AUDIO_VOICE ? 1 : 2) * sizeof(int16_t);
    if (!pcm || !bytes || bytes > INT_MAX || bytes % frame_bytes || volume > 100) return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(tx_lock, portMAX_DELAY);
    esp_err_t result = ESP_ERR_INVALID_STATE;
    if (client != BOARD_AUDIO_NONE && owner == client) {
        result = set_volume(volume);
        if (result == ESP_OK && esp_codec_dev_write(device, pcm, (int)bytes) != ESP_CODEC_DEV_OK) result = ESP_FAIL;
    }
    xSemaphoreGive(tx_lock);
    return result;
}

esp_err_t board_audio_read_voice(int16_t *pcm, size_t samples)
{
    if (!pcm || !samples || samples > INT_MAX / sizeof(*pcm)) return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(rx_lock, portMAX_DELAY);
    esp_err_t result = ESP_ERR_INVALID_STATE;
    if (owner == BOARD_AUDIO_VOICE) {
        result = esp_codec_dev_read(device, pcm, (int)(samples * sizeof(*pcm))) == ESP_CODEC_DEV_OK
                 ? ESP_OK : ESP_FAIL;
    }
    xSemaphoreGive(rx_lock);
    return result;
}

esp_err_t board_audio_wait_voice_drain(void)
{
    xSemaphoreTake(tx_lock, portMAX_DELAY);
    if (owner != BOARD_AUDIO_VOICE) {
        xSemaphoreGive(tx_lock);
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(voice_drain, 0);
    portENTER_CRITICAL(&voice_drain_lock);
    // A full ring after the last write covers every queued buffer. The extra
    // event covers an EOF that was already pending when we armed the wait.
    voice_drain_remaining = VOICE_DMA_DESCRIPTORS + 1;
    portEXIT_CRITICAL(&voice_drain_lock);

    TimeOut_t timeout;
    vTaskSetTimeOutState(&timeout);
    TickType_t remaining = pdMS_TO_TICKS(200);
    bool drained = false;
    do {
        xSemaphoreTake(voice_drain, remaining);
        portENTER_CRITICAL(&voice_drain_lock);
        drained = voice_drain_remaining == 0;
        portEXIT_CRITICAL(&voice_drain_lock);
    } while (!drained && !xTaskCheckForTimeOut(&timeout, &remaining));

    portENTER_CRITICAL(&voice_drain_lock);
    voice_drain_remaining = 0;
    portEXIT_CRITICAL(&voice_drain_lock);
    xSemaphoreGive(tx_lock);
    return drained ? ESP_OK : ESP_ERR_TIMEOUT;
}
