#include <inttypes.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <time.h>

#include "board.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "network.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "radio.h"
#include "render.h"
#include "ui.h"

enum { PREFS_VERSION = 1, KEY_POLL_MS = 5, DEBOUNCE_MS = 20, TOP_HOLD_MS = 650 };
static const char *const TAG = "jc02";
static QueueHandle_t events;
static atomic_bool radio_hold_allowed;
extern const uint8_t alpine[] asm("_binary_alpine_rgb565_start");
extern const uint8_t calendula[] asm("_binary_calendula_rgb565_start");
extern const uint8_t orbit[] asm("_binary_orbit_rgb565_start");

typedef struct { uint8_t version; UiPrefs value; } StoredPrefs;

static uint64_t monotonic_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static UiPrefs load_prefs(void)
{
    nvs_handle_t nvs;
    if (nvs_open("jc02_ui", NVS_READONLY, &nvs) != ESP_OK) return ui_defaults();
    StoredPrefs stored = {0};
    size_t size = sizeof(stored);
    esp_err_t result = nvs_get_blob(nvs, "prefs", &stored, &size);
    nvs_close(nvs);
    if (result != ESP_OK || size != sizeof(stored) || stored.version != PREFS_VERSION ||
        !ui_prefs_valid(&stored.value)) return ui_defaults();
    return stored.value;
}

static esp_err_t save_prefs(const UiPrefs *prefs)
{
    nvs_handle_t nvs;
    esp_err_t result = nvs_open("jc02_ui", NVS_READWRITE, &nvs);
    if (result != ESP_OK) return result;
    const StoredPrefs stored = {.version = PREFS_VERSION, .value = *prefs};
    result = nvs_set_blob(nvs, "prefs", &stored, sizeof(stored));
    if (result == ESP_OK) result = nvs_commit(nvs);
    nvs_close(nvs);
    return result;
}

static void buttons(void *context)
{
    struct Debounce { bool raw, stable; uint64_t since; } keys[BOARD_KEYS] = {0};
    bool top_deferred = false;
    uint64_t top_pressed_at = 0;
    for (unsigned i = 0; i < BOARD_KEYS; ++i) keys[i].raw = keys[i].stable = board_key(i);
    const TickType_t period = pdMS_TO_TICKS(KEY_POLL_MS) ? pdMS_TO_TICKS(KEY_POLL_MS) : 1;
    for (;;) {
        uint64_t now = monotonic_ms();
        for (unsigned i = 0; i < BOARD_KEYS; ++i) {
            bool level = board_key(i);
            if (keys[i].raw != level) {
                keys[i].raw = level;
                keys[i].since = now;
            }
            if (level != keys[i].stable && now - keys[i].since >= DEBOUNCE_MS) {
                keys[i].stable = level;
                if (i == UI_CONFIRM && level && atomic_load(&radio_hold_allowed)) {
                    top_deferred = true;
                    top_pressed_at = now;
                } else if (level || (i == UI_CONFIRM && top_deferred)) {
                    if (i == UI_CONFIRM) top_deferred = false;
                    UiKey key = (UiKey)i;
                    xQueueSend(events, &key, 0);
                }
            }
        }
        if (top_deferred && keys[UI_CONFIRM].raw && now - top_pressed_at >= TOP_HOLD_MS) {
            UiKey key = UI_CONFIRM_HOLD;
            xQueueSend(events, &key, 0);
            top_deferred = false;
        }
        vTaskDelay(period);
    }
}

static void transition_power(UiPower action)
{
    network_stop();
    if (action == UI_POWER_RESTART) esp_restart();
    ESP_ERROR_CHECK(board_backlight(0));
    while (board_key(UI_CONFIRM)) vTaskDelay(1);
    vTaskDelay(pdMS_TO_TICKS(DEBOUNCE_MS));
    while (board_key(UI_CONFIRM)) vTaskDelay(1);
    board_sleep();
}

void app_main(void)
{
    ESP_ERROR_CHECK(board_init());
    ESP_LOGI(TAG, "LCD, backlight and key GPIO ready");
    esp_err_t nvs_status = nvs_flash_init();
    if (nvs_status != ESP_OK) ESP_LOGW(TAG, "Settings storage unavailable: %s", esp_err_to_name(nvs_status));
    esp_err_t net_status = network_init();
    if (net_status != ESP_OK) ESP_LOGW(TAG, "Network unavailable: %s", esp_err_to_name(net_status));
    ESP_ERROR_CHECK_WITHOUT_ABORT(radio_init());

    uint16_t *frame = heap_caps_malloc(LCD_WIDTH * LCD_HEIGHT * sizeof(*frame), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    ESP_ERROR_CHECK(frame ? ESP_OK : ESP_ERR_NO_MEM);
    events = xQueueCreate(12, sizeof(UiKey));
    ESP_ERROR_CHECK(events ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreate(buttons, "keys", 2048, NULL, 6, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);

    Ui ui;
    UiPrefs prefs = load_prefs();
    UiDisplayData display = {.battery = -1, .photos = {alpine, calendula, orbit}};
    ui_init(&ui, &prefs, monotonic_ms(), esp_random());
    unsigned rendered = 0, persisted = 0, previous_light = 0;
    uint64_t update_net_at = 0, battery_at = 0, next_frame_at = 0;
    time_t previous_clock = -1;
    for (;;) {
        UiKey key;
        bool key_event = xQueueReceive(events, &key, pdMS_TO_TICKS(25)) == pdTRUE;
        uint64_t now = monotonic_ms();
        UiScreen previous_screen = ui.screen;
        const bool volume_was_open = ui.radio_volume;
        const unsigned previous_volume = ui_volume(&ui);
        unsigned previous_code = ui.web_code;
        if (ui.screen == UI_WEB || key_event) {
            uint32_t entropy = esp_random();
            if (entropy) ui.random = entropy;
        }
        if (key_event) ui_key(&ui, key, now);
        else ui_tick(&ui, now);
        atomic_store(&radio_hold_allowed, ui_radio_volume_available(&ui));
        if (volume_was_open != ui.radio_volume || (ui.radio_volume && previous_volume != ui_volume(&ui))) {
            ESP_LOGI(TAG, "Radio volume %s: %u%%, stream=%" PRIu32,
                     ui.radio_volume ? (volume_was_open ? "preview" : "opened") : "confirmed",
                     ui_volume(&ui), ui.radio_epoch);
        }
        if (ui.prefs_revision != persisted && (ui.power != UI_NO_POWER_CHANGE || now - ui.idle_since >= 750)) {
            esp_err_t saved = save_prefs(&ui.prefs);
            if (saved != ESP_OK) ESP_LOGW(TAG, "Could not save settings: %s", esp_err_to_name(saved));
            persisted = ui.prefs_revision;
        }
        if (ui.power != UI_NO_POWER_CHANGE) transition_power(ui.power);

        if (now >= update_net_at || ui.screen != previous_screen || ui.web_code != previous_code) {
            const bool had_access = display.hotspot || display.web_url;
            ui_set_signal(&ui, network_update(&ui, &display));
            if (had_access != (display.hotspot || display.web_url)) ++ui.draw_revision;
            update_net_at = now + 250;
        }
        const bool play = ui.radio != RADIO_STOPPED && ui.radio != RADIO_OFFLINE;
        radio_request(ui.radio_epoch, ui.radio_station, play, ui_volume(&ui));
        if (play) ui_radio_feedback(&ui, ui.radio_epoch, radio_feedback(ui.radio_epoch));
        if (now >= battery_at) {
            int battery = board_battery();
            if (battery != display.battery) ++ui.draw_revision;
            display.battery = battery;
            battery_at = now + 10000;
        }
        unsigned light = ui_backlight(&ui);
        time_t clock = time(NULL);
        bool full_clock = ui.screen == UI_CLOCK || ui.screen == UI_STANDBY_CLOCK;
        time_t clock_step = full_clock && ui.prefs.seconds ? clock : clock / 60;
        bool clock_changed = clock_step != previous_clock;
        bool live_frame = ui.carousel_step ||
                          ((ui.screen == UI_GALLERY || ui.screen == UI_STANDBY_PHOTO) && ui.photo == 2) ||
                          ui.screen == UI_WEB;
        if (rendered != ui.draw_revision || clock_changed || (live_frame && now >= next_frame_at)) {
            ui_render(frame, &ui, clock, &display);
            ESP_ERROR_CHECK(board_present(frame));
            if (!rendered || ui.screen != previous_screen || key_event) {
                ESP_LOGI(TAG, "LCD frame ok, view=%u '%s', focus=%u, backlight=%u%%",
                         (unsigned)ui.screen, ui_title(ui.screen), ui.focus, light);
            }
            rendered = ui.draw_revision;
            previous_clock = clock_step;
            next_frame_at = now + (ui.screen == UI_WEB ? 250 : 65);
        }
        if (light != previous_light) {
            ESP_ERROR_CHECK(board_backlight(light));
            previous_light = light;
        }
    }
}
