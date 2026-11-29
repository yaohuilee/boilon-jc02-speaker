#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "alarm_schedule.h"
#include "album_catalog.h"
#include "music_catalog.h"
#include "radio_catalog.h"

typedef enum {
    UI_OFF, UI_SPLASH, UI_HOME, UI_SETTINGS, UI_RADIO, UI_LOCAL, UI_AI, UI_GALLERY,
    UI_CLOCK, UI_STANDBY_CLOCK, UI_STANDBY_PHOTO, UI_WIFI, UI_WEB, UI_BRIGHTNESS,
    UI_VOLUME, UI_STANDBY_SETTINGS, UI_CLOCK_SETTINGS, UI_ALBUM_SETTINGS, UI_ALBUM_BRIGHTNESS, UI_CHIME,
    UI_ALARMS, UI_PROMPTS, UI_REMINDER, UI_LAYOUT, UI_RESTART, UI_SHUTDOWN, UI_ALARM_VOLUME,
    UI_SCREEN_COUNT
} UiScreen;

typedef enum { UI_CONFIRM, UI_PREVIOUS, UI_NEXT, UI_CONFIRM_HOLD } UiKey;
typedef enum { UI_GRID4, UI_GRID9, UI_CAROUSEL, UI_LAYOUT_COUNT } UiLayout;
typedef enum { UI_CHIME_OFF, UI_CHIME_VOICE, UI_CHIME_BELL } UiChime;
typedef enum { UI_NO_POWER_CHANGE, UI_POWER_RESTART, UI_POWER_SLEEP } UiPower;
typedef enum { RADIO_STOPPED, RADIO_CONNECTING, RADIO_ONLINE, RADIO_OFFLINE, RADIO_BUFFERING, RADIO_FAILED } UiRadio;
typedef enum { AI_IDLE, AI_CONNECTING, AI_BINDING, AI_LISTEN, AI_THINK, AI_REPLY, AI_OFFLINE, AI_ERROR } UiDialogue;
typedef enum { UI_EYE_BLINK, UI_EYE_LEFT, UI_EYE_RIGHT, UI_EYE_DROWSY, UI_EYE_GESTURE_COUNT } UiEyeGesture;
enum { UI_EYE_IDLE_MS = 1100, UI_EYE_WAKE_MS = 480, UI_EYE_REPLY_MS = 480 };
typedef enum { UI_VOICE_NONE, UI_VOICE_START, UI_VOICE_FINISH, UI_VOICE_CANCEL } UiVoiceAction;
enum { UI_VOICE_CODE_SIZE = 13, UI_VOICE_TEXT_SIZE = 241, UI_VOICE_PAGE_MS = 2600 };
typedef struct {
    char user[UI_VOICE_TEXT_SIZE], assistant[UI_VOICE_TEXT_SIZE];
} UiVoiceCaptions;
typedef enum {
    ICON_NONE, ICON_RADIO, ICON_MUSIC, ICON_SETTINGS, ICON_CLOCK, ICON_AI, ICON_PHOTO,
    ICON_WIFI, ICON_SUN, ICON_AUDIO, ICON_BELL, ICON_SPEECH, ICON_WEB, ICON_GRID,
    ICON_RESTART, ICON_POWER, ICON_BACK
} UiIcon;

typedef struct {
    uint8_t layout, brightness, volume;
    uint8_t standby_photo, standby_delay, analog, hours12, seconds;
    uint8_t album_rotate, album_interval, album_brightness, fixed_photo;
    uint8_t chime, alarms, prompts;
} UiPrefs;

typedef struct {
    const char *label;
    const char *value;
    UiIcon icon;
    UiScreen target;
} UiChoice;

typedef struct {
    UiPrefs prefs;
    UiScreen screen, return_screen, reminder_source;
    UiPower power;
    unsigned focus, return_focus, photo, reminder;
    uint32_t fixed_album_id;
    AlbumCatalog album;
    unsigned radio_station;
    uint32_t radio_station_id, radio_last_id;
    const RadioCatalog *radio_catalog;
    unsigned prefs_revision, draw_revision, web_code;
    uint64_t now, idle_since, deadline, photo_deadline, web_expires, gallery_saved_until;
    uint32_t radio_epoch, voice_session;
    uint32_t music_session, music_epoch;
    unsigned music_track;
    MusicPrefs music_prefs;
    unsigned music_prefs_revision;
    const MusicCatalog *music_catalog;
    uint32_t random;
    uint8_t signal, level;
    uint8_t alarm_volume, play_timer;
    int8_t carousel_step;
    uint64_t carousel_started;
    bool picking_photo, gallery_confirm, volume_overlay, voice_active, chime_preview;
    bool reminder_toggle, reminder_save_failed, prompt_preview_toggle, prompt_preview_active;
    UiRadio radio;
    MusicPlayback music;
    UiDialogue dialogue;
    uint64_t dialogue_at, eye_idle_at;
    UiEyeGesture eye_gesture;
    UiVoiceAction voice_action;
    char voice_code[UI_VOICE_CODE_SIZE];
    UiVoiceCaptions captions;
    uint64_t user_caption_at, assistant_caption_at;
    AlarmList alarms;
    PromptList prompts;
    AlarmOccurrence next_alarm, next_prompt;
    Alarm ringing_alarm, snoozed_alarm;
    uint64_t alarm_until, snooze_until, alarm_preview_until, play_until;
    unsigned reminder_slot, ringing_slot, snoozed_slot;
} Ui;

enum { UI_PHOTO_COUNT = 3, UI_CAROUSEL_MS = 420, UI_ALARM_VOLUME_DEFAULT = 50, UI_ALARM_VOLUME_MIN = 10 };
#ifdef __cplusplus
extern "C" {
#endif

extern const char *const ui_photos[UI_PHOTO_COUNT];
extern const unsigned ui_album_intervals[];

UiPrefs ui_defaults(void);
UiPrefs ui_fixed_standby_prefs(const UiPrefs *prefs);
bool ui_prefs_valid(const UiPrefs *prefs);
void ui_init(Ui *ui, const UiPrefs *prefs, uint64_t now, uint32_t seed);
void ui_key(Ui *ui, UiKey key, uint64_t now);
void ui_tick(Ui *ui, uint64_t now);
unsigned ui_photo_count(const Ui *ui);
uint32_t ui_photo_id(const Ui *ui);
void ui_album_update(Ui *ui, const AlbumCatalog *catalog);
void ui_set_signal(Ui *ui, unsigned signal);
void ui_radio_feedback(Ui *ui, uint32_t epoch, UiRadio state);
void ui_radio_catalog(Ui *ui, const RadioCatalog *catalog);
const RadioStation *ui_radio_station(const Ui *ui);
bool ui_music_page(const Ui *ui);
bool ui_music_playing(const Ui *ui);
bool ui_is_play_timer(const Ui *ui, unsigned index);
const char *ui_play_timer_label(const Ui *ui, char *buffer, size_t capacity);
unsigned ui_play_remaining_minutes(const Ui *ui);
const char *ui_standby_playback_title(const Ui *ui);
const char *ui_music_mode_label(const Ui *ui);
void ui_music_catalog(Ui *ui, const MusicCatalog *catalog);
void ui_music_feedback(Ui *ui, MusicPlayback state);
void ui_voice_feedback(Ui *ui, uint32_t session, UiDialogue state, const char *code);
void ui_voice_captions(Ui *ui, uint32_t session, const UiVoiceCaptions *captions);
const char *ui_title(UiScreen screen);
unsigned ui_count(const Ui *ui);
UiChoice ui_choice(const Ui *ui, unsigned index, char *buffer, size_t capacity);
const char *ui_reminder_text(const Ui *ui);
bool ui_reminder_enabled(const Ui *ui);
bool ui_prompt_preview_available(const Ui *ui);
void ui_prompt_preview_feedback(Ui *ui, bool active);
int ui_reminder_slot(const Ui *ui, UiScreen screen, unsigned index);
void ui_alarm_update(Ui *ui, const AlarmList *list);
void ui_prompt_update(Ui *ui, const PromptList *list);
void ui_reminder_next(Ui *ui, AlarmOccurrence alarm, AlarmOccurrence prompt);
void ui_alarm_ring(Ui *ui, const Alarm *alarm, unsigned slot);
unsigned ui_backlight(const Ui *ui);
unsigned ui_volume(const Ui *ui);
unsigned ui_alarm_audio_level(const Ui *ui);
bool ui_quick_volume_available(const Ui *ui);
bool ui_top_hold_available(const Ui *ui);
bool ui_eyes_animated(const Ui *ui);
bool ui_is_menu(UiScreen screen);

#ifdef __cplusplus
}
#endif
