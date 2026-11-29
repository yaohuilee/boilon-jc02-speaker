#include <inttypes.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <time.h>

#include "album.h"
#include "album_web.h"
#include "alarm_sound.h"
#include "alarm_store.h"
#include "audio.h"
#include "board.h"
#include "chime.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "network.h"
#include "music.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "radio.h"
#include "radio_store.h"
#include "render.h"
#include "ui.h"
#include "voice/device_tools.h"
#include "voice/voice.h"
#ifdef CONFIG_JC02_DEBUG_KEYS
#include "debug_keys.h"
#endif

enum { PREFS_VERSION = 2, KEY_POLL_MS = 5, DEBOUNCE_MS = 20, TOP_HOLD_MS = 650 };
static const char *const TAG = "jc02";
static QueueHandle_t events;
static atomic_bool top_hold_allowed;
extern const uint8_t alpine[] asm("_binary_alpine_rgb565_start");
extern const uint8_t calendula[] asm("_binary_calendula_rgb565_start");
extern const uint8_t caption_font[] asm("_binary_caption_font_bin_start");
extern const uint8_t orbit[] asm("_binary_orbit_rgb565_start");

typedef struct { uint8_t version; UiPrefs value; } LegacyPrefs;
typedef struct { uint8_t version; UiPrefs value; uint32_t fixed_album_id; } StoredPrefs;

static uint64_t monotonic_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static UiPrefs load_prefs(uint32_t *fixed_album_id, uint32_t *last_station_id)
{
    nvs_handle_t nvs;
    if (nvs_open("jc02_ui", NVS_READONLY, &nvs) != ESP_OK) return ui_defaults();
    nvs_get_u32(nvs, "last_station", last_station_id);
    StoredPrefs stored = {0};
    size_t size = sizeof(stored);
    esp_err_t result = nvs_get_blob(nvs, "prefs", &stored, &size);
    UiPrefs prefs = ui_defaults();
    if (result == ESP_OK && ui_prefs_valid(&stored.value)) {
        if (size == sizeof(stored) && stored.version == PREFS_VERSION) {
            prefs = stored.value;
            *fixed_album_id = stored.fixed_album_id;
        } else if (size == sizeof(LegacyPrefs) && stored.version == 1) {
            prefs = stored.value;
            nvs_get_u32(nvs, "fixed_album", fixed_album_id);
        }
    }
    nvs_close(nvs);
    return prefs;
}

static esp_err_t save_prefs(const UiPrefs *prefs, uint32_t fixed_album_id)
{
    nvs_handle_t nvs;
    esp_err_t result = nvs_open("jc02_ui", NVS_READWRITE, &nvs);
    if (result != ESP_OK) return result;
    const StoredPrefs stored = {.version = PREFS_VERSION, .value = *prefs, .fixed_album_id = fixed_album_id};
    result = nvs_set_blob(nvs, "prefs", &stored, sizeof(stored));
    if (result == ESP_OK) result = nvs_commit(nvs);
    nvs_close(nvs);
    return result;
}

static esp_err_t save_last_station(uint32_t station_id)
{
    nvs_handle_t nvs;
    esp_err_t result = nvs_open("jc02_ui", NVS_READWRITE, &nvs);
    if (result != ESP_OK) return result;
    result = nvs_set_u32(nvs, "last_station", station_id);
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
                if (i == UI_CONFIRM && level && atomic_load(&top_hold_allowed)) {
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
    ESP_LOGI(TAG, "Entering deep sleep, EXT0 top-key wake");
    board_sleep();
}

void app_main(void)
{
    ESP_ERROR_CHECK(board_init());
    ESP_LOGI(TAG, "LCD, backlight and key GPIO ready");
    if (esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_EXT0) ESP_LOGI(TAG, "Deep-sleep wake: EXT0 top key");
    esp_err_t nvs_status = nvs_flash_init();
    if (nvs_status != ESP_OK) ESP_LOGW(TAG, "Settings storage unavailable: %s", esp_err_to_name(nvs_status));
    ESP_ERROR_CHECK_WITHOUT_ABORT(alarm_store_init());
    esp_err_t net_status = network_init();
    if (net_status != ESP_OK) ESP_LOGW(TAG, "Network unavailable: %s", esp_err_to_name(net_status));
    board_audio_init();
    ESP_ERROR_CHECK_WITHOUT_ABORT(radio_store_init());
    ESP_ERROR_CHECK_WITHOUT_ABORT(radio_init());
    ESP_ERROR_CHECK_WITHOUT_ABORT(sd_card_init());
    ESP_ERROR_CHECK_WITHOUT_ABORT(music_init());
    ESP_ERROR_CHECK_WITHOUT_ABORT(album_init());
    ESP_ERROR_CHECK_WITHOUT_ABORT(voice_init());
    ESP_ERROR_CHECK_WITHOUT_ABORT(chime_init());
    ESP_ERROR_CHECK_WITHOUT_ABORT(alarm_sound_init());

    uint16_t *frame = heap_caps_malloc(LCD_WIDTH * LCD_HEIGHT * sizeof(*frame), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    ESP_ERROR_CHECK(frame ? ESP_OK : ESP_ERR_NO_MEM);
    events = xQueueCreate(12, sizeof(UiKey));
    ESP_ERROR_CHECK(events ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreate(buttons, "keys", 2048, NULL, 6, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);

    static Ui ui;
    uint32_t fixed_album_id = 0;
    uint32_t saved_station_id = 0;
    UiPrefs prefs = load_prefs(&fixed_album_id, &saved_station_id);
    UiDisplayData display = {.battery = -1, .photos = {alpine, calendula, orbit}, .caption_font = caption_font};
    ui_init(&ui, &prefs, monotonic_ms(), esp_random());
    unsigned saved_alarm_volume = alarm_sound_load_volume();
    ui.alarm_volume = saved_alarm_volume;
    if (saved_station_id) ui.radio_station_id = ui.radio_last_id = saved_station_id;
    ui.fixed_album_id = fixed_album_id;
    ui.music_prefs = music_load_prefs();
    if (fixed_album_id) album_rescan();
    uint8_t *album_pixels = heap_caps_malloc(ALBUM_FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    static AlbumCatalog photos;
    unsigned album_revision = 0;
#ifdef CONFIG_JC02_DEBUG_KEYS
    ESP_ERROR_CHECK_WITHOUT_ABORT(debug_keys_init());
#endif
    unsigned rendered = 0, persisted = 0, previous_light = 0;
    uint64_t update_net_at = 0, battery_at = 0, next_frame_at = 0;
    unsigned music_prefs_seen = 0, music_prefs_saved = 0;
    uint64_t save_music_at = 0;
    uint64_t retry_station_at = 0;
    time_t previous_clock = -1;
    bool last_eyes_animated = false, voice_open = false;
    AlarmClock alarm_clock = {0};
    static AlarmList alarms;
    static PromptList prompts;
    static MusicCatalog tracks;
    static RadioCatalog stations;
    unsigned station_revision = 0;
    unsigned catalog_revision = 0;
    unsigned alarm_revision = 0, prompt_revision = 0, prompt_generation = 0;
    time_t reminder_minute = -1;
    bool alarm_was_enabled = false, prompt_was_enabled = false;
    AlarmOccurrence next_alarm = {0}, next_prompt = {0};
    uint64_t previous_snooze = 0;
    time_t snooze_at = 0;
    for (;;) {
        UiKey key;
        TickType_t wait_ticks = pdMS_TO_TICKS(25);
        if (ui_eyes_animated(&ui)) {
            const uint64_t before_wait = monotonic_ms();
            if (before_wait >= next_frame_at) wait_ticks = 0;
            else if (next_frame_at - before_wait < 25) {
                wait_ticks = pdMS_TO_TICKS(next_frame_at - before_wait) + 1;
            }
        }
        bool key_event = xQueueReceive(events, &key, wait_ticks) == pdTRUE;
        uint64_t now = monotonic_ms();
        UiScreen previous_screen = ui.screen;
        if ((ui.screen == UI_CHIME && chime_preview_playing()) || ui.prompt_preview_active) ui.idle_since = now;
        const bool volume_was_open = ui.volume_overlay;
        const unsigned previous_volume = ui_volume(&ui);
        unsigned previous_code = ui.web_code;
        if (ui.screen == UI_WEB || key_event) {
            uint32_t entropy = esp_random();
            if (entropy) ui.random = entropy;
        }
        if (key_event) ui_key(&ui, key, now);
        else ui_tick(&ui, now);
        voice_device_tools_update(&ui, display.battery);
        if (volume_was_open != ui.volume_overlay || (ui.volume_overlay && previous_volume != ui_volume(&ui))) {
            const char *action = ui.volume_overlay ? (volume_was_open ? "preview" : "opened") : "confirmed";
            if (ui.screen == UI_AI) ESP_LOGI(TAG, "AI volume %s: %u%%", action, ui_volume(&ui));
            else if (ui.screen == UI_RADIO) {
                ESP_LOGI(TAG, "Radio volume %s: %u%%, stream=%" PRIu32, action, ui_volume(&ui), ui.radio_epoch);
            }
        }
        const AlbumWebSelection selection = album_web_selection();
        bool web_photo_saved = false;
        if (selection.ticket) {
            const UiPrefs prefs = ui_fixed_standby_prefs(&ui.prefs);
            const esp_err_t saved = save_prefs(&prefs, selection.photo_id);
            web_photo_saved = saved == ESP_OK;
            if (web_photo_saved) {
                ui.prefs = prefs;
                ui.fixed_album_id = selection.photo_id;
                persisted = ++ui.prefs_revision;
                ++ui.draw_revision;
            } else {
                ESP_LOGW(TAG, "Could not save Web standby photo: %s", esp_err_to_name(saved));
            }
        }
        album_web_publish(&ui, selection.ticket, web_photo_saved);
        if (ui.prefs_revision != persisted && (ui.power != UI_NO_POWER_CHANGE || now - ui.idle_since >= 750)) {
            esp_err_t saved = save_prefs(&ui.prefs, ui.fixed_album_id);
            if (saved != ESP_OK) ESP_LOGW(TAG, "Could not save settings: %s", esp_err_to_name(saved));
            persisted = ui.prefs_revision;
        }
        if (music_prefs_seen != ui.music_prefs_revision) {
            music_prefs_seen = ui.music_prefs_revision;
            save_music_at = now + 2000;
        }
        if (music_prefs_seen != music_prefs_saved && (now >= save_music_at || ui.power != UI_NO_POWER_CHANGE)) {
            const esp_err_t saved = music_save_prefs(ui.music_prefs);
            if (saved == ESP_OK) music_prefs_saved = music_prefs_seen;
            else {
                ESP_LOGW(TAG, "Could not save music settings: %s", esp_err_to_name(saved));
                save_music_at = now + 15000;
            }
        }
        if (ui.power != UI_NO_POWER_CHANGE) {
            chime_prompt_settings(0);
            chime_prompt_preview_cancel();
            chime_update(0, UI_CHIME_OFF, 0, true, false, false);
            transition_power(ui.power);
        }

        if (now >= update_net_at || ui.screen != previous_screen || ui.web_code != previous_code) {
            const bool had_access = display.hotspot || display.web_url;
            ui_set_signal(&ui, network_update(&ui, &display));
            if (had_access != (display.hotspot || display.web_url)) ++ui.draw_revision;
            update_net_at = now + 250;
        }
        const time_t clock = time(NULL);
        if (ui.reminder_toggle) {
            ui.reminder_toggle = false;
            const unsigned slot = ui.reminder_slot;
            esp_err_t saved;
            if (ui.reminder_source == UI_ALARMS) {
                Alarm alarm = ui.alarms.slots[slot];
                alarm.enabled ^= 1;
                saved = alarm_store_save(alarm_revision, slot, &alarm);
            } else {
                Prompt prompt = ui.prompts.slots[slot];
                prompt.enabled ^= 1;
                saved = prompt_store_save(prompt_revision, slot, &prompt);
            }
            ui.reminder_save_failed = saved != ESP_OK;
            if (saved != ESP_OK) ESP_LOGW(TAG, "Could not update reminder: %s", esp_err_to_name(saved));
            ++ui.draw_revision;
        }
        const unsigned new_alarm_revision = alarm_store_read(&alarms, alarm_revision);
        const unsigned new_prompt_revision = prompt_store_read(&prompts, prompt_revision);
        const bool alarm_enabled = ui.prefs.alarms, prompt_enabled = ui.prefs.prompts;
        const bool new_minute = reminder_minute != clock / 60;
        if (alarm_revision != new_alarm_revision || new_minute || alarm_enabled != alarm_was_enabled) {
            if (alarm_revision != new_alarm_revision) ui_alarm_update(&ui, &alarms);
            next_alarm = alarm_enabled ? alarm_next(&alarms, clock) : (AlarmOccurrence){0};
            alarm_revision = new_alarm_revision;
            alarm_was_enabled = alarm_enabled;
        }
        if (prompt_revision != new_prompt_revision || prompt_enabled != prompt_was_enabled) {
            if (prompt_revision != new_prompt_revision) ui_prompt_update(&ui, &prompts);
            prompt_revision = new_prompt_revision;
            prompt_was_enabled = prompt_enabled;
            if (++prompt_generation == 0) ++prompt_generation;
            chime_prompt_settings(prompt_enabled ? prompt_generation : 0);
            next_prompt = prompt_enabled ? prompt_next(&prompts, clock) : (AlarmOccurrence){0};
        } else if (new_minute && prompt_enabled) {
            next_prompt = prompt_next(&prompts, clock);
        }
        reminder_minute = clock / 60;
        const time_t boundary = alarm_clock_tick(&alarm_clock, clock);
        const int alarm_slot = alarm_enabled && boundary ? alarm_at(&alarms, boundary) : -1;
        const bool snooze_due = ui.snooze_until && now >= ui.snooze_until;
        if (alarm_slot >= 0 && ui.screen != UI_OFF && ui.screen != UI_SPLASH) {
            ui_alarm_ring(&ui, &alarms.slots[alarm_slot], alarm_slot);
            ESP_LOGI(TAG, "Alarm started: slot=%d", alarm_slot);
        } else if (snooze_due && !ui.alarm_until && alarm_enabled) {
            ui_alarm_ring(&ui, &ui.snoozed_alarm, ui.snoozed_slot);
            ESP_LOGI(TAG, "Snoozed alarm started");
        }
        if (snooze_due) ui.snooze_until = 0;
        if (previous_snooze != ui.snooze_until) {
            previous_snooze = ui.snooze_until;
            snooze_at = ui.snooze_until ? clock + (time_t)((ui.snooze_until - now + 999) / 1000) : 0;
            if (snooze_at) ESP_LOGI(TAG, "Alarm snoozed for 5 minutes");
        }
        ui_reminder_next(&ui, snooze_at && (!next_alarm.at || snooze_at < next_alarm.at)
                             ? (AlarmOccurrence){.at = snooze_at} : next_alarm, next_prompt);
        network_publish_reminders(&(WebReminderStatus){
            .alarms_enabled = alarm_enabled, .prompts_enabled = prompt_enabled,
            .time_valid = clock >= ALARM_TIME_VALID, .next_alarm = ui.next_alarm.at,
            .next_prompt = ui.next_prompt.at, .alarm_revision = alarm_revision,
            .prompt_revision = prompt_revision,
        });
        const bool ringing = ui.alarm_until != 0;
        atomic_store(&top_hold_allowed, ui_top_hold_available(&ui));
        const unsigned updated_stations = radio_store_read(&stations, station_revision);
        if (updated_stations != station_revision) {
            station_revision = updated_stations;
            ui_radio_catalog(&ui, &stations);
        }
        const bool play = ui.radio != RADIO_STOPPED && ui.radio != RADIO_OFFLINE;
        const bool local_page = ui_music_page(&ui);
        const bool local_play = local_page && ui_music_playing(&ui);
        music_request(local_page ? ui.music_session : 0, ui.music_epoch,
                      local_play ? (int)ui.music_track : -1, ui_volume(&ui));
        if (local_page) {
            if (!ui.music_catalog) catalog_revision = 0;
            const unsigned ready = music_catalog(ui.music_session, catalog_revision, &tracks);
            if (ready != catalog_revision) {
                catalog_revision = ready;
                ui_music_catalog(&ui, &tracks);
            }
            if (local_play) ui_music_feedback(&ui, music_feedback(ui.music_session, ui.music_epoch));
        }
        const unsigned alarm_level = ui_alarm_audio_level(&ui);
        chime_update(clock, ringing ? UI_CHIME_OFF : ui.prefs.chime, ui_volume(&ui),
                     play || local_play || ui.voice_active || alarm_level != 0,
                     ui.screen == UI_CHIME, ui.chime_preview);
        if (!ui_prompt_preview_available(&ui) || !ui.prefs.volume) {
            chime_prompt_preview_cancel();
        } else if (ui.prompt_preview_toggle) {
            if (chime_prompt_preview_active()) chime_prompt_preview_cancel();
            else chime_prompt_preview_start(ui_reminder_text(&ui));
        }
        ui.prompt_preview_toggle = false;
        ui_prompt_preview_feedback(&ui, chime_prompt_preview_active());
        if (boundary && prompt_enabled && ui.prefs.volume && ui.screen != UI_SPLASH && ui.screen != UI_OFF) {
            chime_prompt_queue(boundary, &prompts, prompt_due(&prompts, boundary), prompt_generation);
        }
        ui.chime_preview = false;
        radio_request(ui.radio_epoch, ui_radio_station(&ui), play, ui_volume(&ui));
        if (play) ui_radio_feedback(&ui, ui.radio_epoch, radio_feedback(ui.radio_epoch));
        if (ui.radio_last_id != saved_station_id && now >= retry_station_at) {
            const esp_err_t saved = save_last_station(ui.radio_last_id);
            if (saved == ESP_OK) saved_station_id = ui.radio_last_id;
            else {
                ESP_LOGW(TAG, "Could not save last radio station: %s", esp_err_to_name(saved));
                retry_station_at = now + 15000;
            }
        }
        voice_volume(ui_volume(&ui));
        const bool voice_should_open = ui.screen == UI_AI && !ringing;
        if (voice_open != voice_should_open) {
            voice_page(voice_should_open);
            voice_open = voice_should_open;
        }
        const bool photo_view = ui.screen == UI_GALLERY || ui.screen == UI_STANDBY_PHOTO;
        if ((photo_view || ui.screen == UI_ALBUM_SETTINGS) && ui.screen != previous_screen) album_rescan();
        const unsigned photo_catalog = album_catalog(album_revision, &photos);
        if (photo_catalog != album_revision) {
            album_revision = photo_catalog;
            ui_album_update(&ui, &photos);
        }
        const uint32_t photo_id = photo_view && album_pixels ? ui_photo_id(&ui) : 0;
        album_request(photo_id);
        const unsigned photo_frame = album_frame(photo_id, display.album_frame, album_pixels);
        if (photo_frame != display.album_frame) {
            display.album_frame = photo_frame;
            display.album_pixels = photo_frame ? album_pixels : NULL;
            ++ui.draw_revision;
        }
        alarm_sound_update(ringing, alarm_level);
        if (ui.alarm_volume != saved_alarm_volume) {
            ESP_ERROR_CHECK_WITHOUT_ABORT(alarm_sound_save_volume(ui.alarm_volume));
            saved_alarm_volume = ui.alarm_volume;
        }
        if (ui.voice_action != UI_VOICE_NONE) {
            if (ui.screen == UI_AI) voice_command(ui.voice_session, ui.voice_action);
            ui.voice_action = UI_VOICE_NONE;
        }
        if (ui.voice_active) {
            UiDialogue state;
            char code[UI_VOICE_CODE_SIZE];
            static UiVoiceCaptions captions;
            if (voice_status(ui.voice_session, &state, code, &captions)) {
                ui_voice_captions(&ui, ui.voice_session, &captions);
                ui_voice_feedback(&ui, ui.voice_session, state, code);
            }
        }
#ifdef CONFIG_JC02_DEBUG_KEYS
        debug_keys_poll(events, &ui, &display);
#endif
        if (now >= battery_at) {
            int battery = board_battery();
            if (battery != display.battery) ++ui.draw_revision;
            display.battery = battery;
            battery_at = now + 10000;
        }
        unsigned light = ui_backlight(&ui);
        bool full_clock = ui.screen == UI_CLOCK || ui.screen == UI_STANDBY_CLOCK;
        time_t clock_step = full_clock && ui.prefs.seconds ? clock : clock / 60;
        bool clock_changed = clock_step != previous_clock;
        const bool animated_eyes = ui_eyes_animated(&ui);
        const bool refresh_eyes = animated_eyes || (last_eyes_animated && voice_should_open && !ui.volume_overlay);
        bool live_frame = refresh_eyes || ui.carousel_step ||
                          ((ui.screen == UI_GALLERY || ui.screen == UI_STANDBY_PHOTO) && ui.photo == 2) ||
                          ui.screen == UI_WEB;
        const bool full_redraw = rendered != ui.draw_revision || clock_changed;
        if (full_redraw || (live_frame && now >= next_frame_at)) {
            if (refresh_eyes && !full_redraw) {
                ui_render_eyes(frame, &ui);
                ESP_ERROR_CHECK(board_present_rows(frame, UI_EYES_TOP, UI_EYES_BOTTOM));
            } else {
                ui_render(frame, &ui, clock, &display);
                ESP_ERROR_CHECK(board_present(frame));
            }
            if (!rendered || ui.screen != previous_screen || key_event) {
                ESP_LOGI(TAG, "LCD frame ok, view=%u '%s', focus=%u, backlight=%u%%",
                         (unsigned)ui.screen, ui_title(ui.screen), ui.focus, light);
            }
            rendered = ui.draw_revision;
            previous_clock = clock_step;
            last_eyes_animated = animated_eyes;
            next_frame_at = now + (animated_eyes ? 45 : (ui.screen == UI_WEB ? 250 : 65));
        }
        if (light != previous_light) {
            ESP_ERROR_CHECK(board_backlight(light));
            previous_light = light;
        }
    }
}
