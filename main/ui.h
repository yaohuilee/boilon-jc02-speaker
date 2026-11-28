#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    UI_OFF, UI_SPLASH, UI_HOME, UI_SETTINGS, UI_RADIO, UI_LOCAL, UI_AI, UI_GALLERY,
    UI_CLOCK, UI_STANDBY_CLOCK, UI_STANDBY_PHOTO, UI_WIFI, UI_WEB, UI_BRIGHTNESS,
    UI_VOLUME, UI_STANDBY_SETTINGS, UI_CLOCK_SETTINGS, UI_ALBUM_SETTINGS, UI_ALBUM_BRIGHTNESS, UI_CHIME,
    UI_ALARMS, UI_PROMPTS, UI_REMINDER, UI_LAYOUT, UI_RESTART, UI_SHUTDOWN,
    UI_SCREEN_COUNT
} UiScreen;

typedef enum { UI_CONFIRM, UI_PREVIOUS, UI_NEXT, UI_CONFIRM_HOLD } UiKey;
typedef enum { UI_GRID4, UI_GRID9, UI_CAROUSEL, UI_LAYOUT_COUNT } UiLayout;
typedef enum { UI_NO_POWER_CHANGE, UI_POWER_RESTART, UI_POWER_SLEEP } UiPower;
typedef enum { RADIO_STOPPED, RADIO_CONNECTING, RADIO_ONLINE, RADIO_OFFLINE, RADIO_BUFFERING, RADIO_FAILED } UiRadio;
typedef enum { STATION_ECONOMY, STATION_CHINA, STATION_MUSIC, UI_STATION_COUNT } UiStation;
typedef enum { AI_IDLE, AI_LISTEN, AI_THINK, AI_REPLY } UiDialogue;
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
    UiStation radio_station;
    unsigned prefs_revision, draw_revision, web_code;
    uint64_t now, idle_since, deadline, photo_deadline, web_expires;
    uint32_t radio_epoch;
    uint32_t random;
    uint8_t signal, level;
    int8_t carousel_step;
    uint64_t carousel_started;
    bool picking_photo, radio_volume;
    UiRadio radio;
    UiDialogue dialogue;
} Ui;

enum { UI_PHOTO_COUNT = 3, UI_CAROUSEL_MS = 420 };
extern const char *const ui_stations[UI_STATION_COUNT];
extern const char *const ui_photos[UI_PHOTO_COUNT];
extern const unsigned ui_album_intervals[];

UiPrefs ui_defaults(void);
bool ui_prefs_valid(const UiPrefs *prefs);
void ui_init(Ui *ui, const UiPrefs *prefs, uint64_t now, uint32_t seed);
void ui_key(Ui *ui, UiKey key, uint64_t now);
void ui_tick(Ui *ui, uint64_t now);
void ui_set_signal(Ui *ui, unsigned signal);
void ui_radio_feedback(Ui *ui, uint32_t epoch, UiRadio state);
const char *ui_title(UiScreen screen);
unsigned ui_count(const Ui *ui);
UiChoice ui_choice(const Ui *ui, unsigned index, char *buffer, size_t capacity);
const char *ui_reminder_text(const Ui *ui);
unsigned ui_backlight(const Ui *ui);
unsigned ui_volume(const Ui *ui);
bool ui_radio_volume_available(const Ui *ui);
bool ui_is_menu(UiScreen screen);
