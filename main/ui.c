#include "ui.h"

#include <stdio.h>
#include <string.h>

#define ARRAY_COUNT(a) (sizeof(a) / sizeof((a)[0]))

const char *const ui_photos[] = {"高山湖泊", "金盏花", "轨道动图"};
const unsigned ui_album_intervals[] = {3, 5, 8, 10, 15, 30, 60};

unsigned ui_photo_count(const Ui *ui)
{
    return UI_PHOTO_COUNT + ui->album.count;
}

uint32_t ui_photo_id(const Ui *ui)
{
    return ui->photo >= UI_PHOTO_COUNT && ui->photo < ui_photo_count(ui)
        ? ui->album.entries[ui->photo - UI_PHOTO_COUNT].id : 0;
}

static unsigned photo_by_id(const Ui *ui, uint32_t id)
{
    if (id) {
        for (unsigned i = 0; i < ui->album.count; ++i) {
            if (ui->album.entries[i].id == id) return UI_PHOTO_COUNT + i;
        }
    }
    return ui->prefs.fixed_photo;
}

static unsigned fixed_photo(const Ui *ui)
{
    return photo_by_id(ui, ui->fixed_album_id);
}

static const char *fixed_photo_name(const Ui *ui)
{
    const unsigned index = fixed_photo(ui);
    return index < UI_PHOTO_COUNT ? ui_photos[index] : ui->album.entries[index - UI_PHOTO_COUNT].name;
}

void ui_album_update(Ui *ui, const AlbumCatalog *catalog)
{
    const uint32_t selected = ui_photo_id(ui);
    ui->album = *catalog;
    if (ui->screen == UI_STANDBY_PHOTO && !ui->prefs.album_rotate) {
        ui->photo = fixed_photo(ui);
    } else if (selected) {
        ui->photo = photo_by_id(ui, selected);
        if (!ui_photo_id(ui)) ui->gallery_confirm = false;
    }
    ++ui->draw_revision;
}
static const unsigned standby_seconds[] = {15, 30, 60, 120, 300, 0};
static const unsigned play_timer_minutes[] = {0, 15, 30, 60};
static const char *const layout_labels[] = {"四宫格", "九宫格", "跑马灯"};
static const char *const chime_labels[] = {"关闭", "语音报时", "江汉关钟声"};
static const char *const music_modes[MUSIC_MODE_COUNT] = {"顺序播放", "列表循环", "单曲循环"};
static const char *const titles[UI_SCREEN_COUNT] = {
    [UI_HOME] = "主菜单", [UI_SETTINGS] = "系统设置", [UI_RADIO] = "收音机",
    [UI_LOCAL] = "本地音乐", [UI_AI] = "小智 AI", [UI_GALLERY] = "相册",
    [UI_CLOCK] = "时钟", [UI_STANDBY_CLOCK] = "待机时钟", [UI_WIFI] = "配网模式",
    [UI_WEB] = "Web 配置", [UI_BRIGHTNESS] = "屏幕亮度", [UI_VOLUME] = "音量设置",
    [UI_STANDBY_SETTINGS] = "待机设置", [UI_CLOCK_SETTINGS] = "时钟设置",
    [UI_ALBUM_SETTINGS] = "相册设置", [UI_ALBUM_BRIGHTNESS] = "相册亮度", [UI_CHIME] = "整点报时", [UI_ALARMS] = "闹钟",
    [UI_PROMPTS] = "语音提示", [UI_REMINDER] = "提醒详情", [UI_LAYOUT] = "菜单布局",
    [UI_RESTART] = "重启", [UI_SHUTDOWN] = "关机", [UI_ALARM_VOLUME] = "闹钟音量",
};
static const UiChoice home[] = {
    {"收音机", NULL, ICON_RADIO, UI_RADIO}, {"本地音乐", NULL, ICON_MUSIC, UI_LOCAL},
    {"系统设置", NULL, ICON_SETTINGS, UI_SETTINGS}, {"时钟", NULL, ICON_CLOCK, UI_CLOCK},
    {"小智 AI", NULL, ICON_AI, UI_AI}, {"相册", NULL, ICON_PHOTO, UI_GALLERY},
};
static const UiChoice settings[] = {
    {"配置网络", NULL, ICON_WIFI, UI_WIFI}, {"屏幕亮度", NULL, ICON_SUN, UI_BRIGHTNESS},
    {"音量设置", NULL, ICON_AUDIO, UI_VOLUME}, {"待机设置", NULL, ICON_CLOCK, UI_STANDBY_SETTINGS},
    {"时钟设置", NULL, ICON_CLOCK, UI_CLOCK_SETTINGS}, {"相册设置", NULL, ICON_PHOTO, UI_ALBUM_SETTINGS},
    {"整点报时", NULL, ICON_BELL, UI_CHIME}, {"闹钟", NULL, ICON_CLOCK, UI_ALARMS},
    {"语音提示", NULL, ICON_SPEECH, UI_PROMPTS}, {"Web 配置", NULL, ICON_WEB, UI_WEB},
    {"菜单布局", NULL, ICON_GRID, UI_LAYOUT}, {"重启", NULL, ICON_RESTART, UI_RESTART},
    {"关机", NULL, ICON_POWER, UI_SHUTDOWN}, {"返回", NULL, ICON_BACK, UI_HOME},
};
static const UiChoice back = {"返回", NULL, ICON_BACK, UI_SETTINGS};

UiPrefs ui_defaults(void)
{
    return (UiPrefs){.layout = UI_GRID9, .brightness = 100, .volume = 50, .standby_delay = 1,
                     .seconds = 1, .album_rotate = 1, .album_interval = 2, .album_brightness = 50};
}

UiPrefs ui_fixed_standby_prefs(const UiPrefs *prefs)
{
    UiPrefs fixed = *prefs;
    fixed.standby_photo = 1;
    fixed.album_rotate = 0;
    return fixed;
}

bool ui_prefs_valid(const UiPrefs *p)
{
    return p && p->layout < UI_LAYOUT_COUNT && p->brightness >= 10 && p->brightness <= 100 &&
           p->volume <= 100 && p->standby_photo <= 1 && p->standby_delay < ARRAY_COUNT(standby_seconds) &&
           p->analog <= 1 && p->hours12 <= 1 && p->seconds <= 1 && p->album_rotate <= 1 &&
           p->album_interval < ARRAY_COUNT(ui_album_intervals) && p->album_brightness >= 10 &&
           p->album_brightness <= 100 && p->fixed_photo < UI_PHOTO_COUNT &&
           p->chime < ARRAY_COUNT(chime_labels) && p->alarms <= 1 && p->prompts <= 1;
}

static void schedule_idle_eyes(Ui *ui)
{
    uint32_t sample = (uint32_t)ui->now ^ ui->random;
    sample = (sample ^ (sample >> 16)) * UINT32_C(0x7feb352d);
    sample ^= sample >> 15;
    ui->eye_idle_at = ui->now + 1800 + (sample >> 8) % 2800;
    ui->eye_gesture = (UiEyeGesture)(sample % UI_EYE_GESTURE_COUNT);
}

static void set_dialogue(Ui *ui, UiDialogue state)
{
    if (ui->dialogue == state) return;
    ui->dialogue = state;
    ui->dialogue_at = ui->now;
    if (state == AI_IDLE && ui->screen == UI_AI) schedule_idle_eyes(ui);
}

static void show(Ui *ui, UiScreen screen, unsigned focus)
{
    if (screen != UI_ALARM_VOLUME) ui->alarm_preview_until = 0;
    if (screen == UI_AI && ui->screen != UI_AI && ui->dialogue == AI_IDLE) schedule_idle_eyes(ui);
    if (ui->screen == UI_GALLERY && screen != UI_GALLERY) {
        ui->gallery_confirm = false;
        ui->gallery_saved_until = 0;
    }
    ui->screen = screen;
    ui->focus = focus;
    ui->idle_since = ui->now;
    ui->carousel_step = 0;
    ++ui->draw_revision;
}

void ui_init(Ui *ui, const UiPrefs *prefs, uint64_t now, uint32_t seed)
{
    *ui = (Ui){.now = now, .random = seed ? seed : 1, .alarm_volume = UI_ALARM_VOLUME_DEFAULT};
    ui->prefs = ui_prefs_valid(prefs) ? *prefs : ui_defaults();
    ui_radio_catalog(ui, &radio_defaults);
    show(ui, UI_SPLASH, 0);
    ui->deadline = now + 1000;
}

const char *ui_title(UiScreen screen)
{
    return screen < UI_SCREEN_COUNT && titles[screen] ? titles[screen] : "";
}

bool ui_is_menu(UiScreen screen)
{
    return screen == UI_HOME || screen == UI_SETTINGS || screen == UI_RADIO || screen == UI_LOCAL;
}

unsigned ui_count(const Ui *ui)
{
    switch (ui->screen) {
    case UI_HOME: return ARRAY_COUNT(home);
    case UI_SETTINGS: return ARRAY_COUNT(settings);
    case UI_RADIO: return ui->radio_catalog->count ? ui->radio_catalog->count + 2 : 1;
    case UI_LOCAL:
        return !ui->music_catalog ? 1 : !ui->music_catalog->count ? 2 : ui->music_catalog->count + 4;
    case UI_STANDBY_SETTINGS: case UI_CHIME: return 3;
    case UI_ALARMS: {
        unsigned count = 3;
        for (unsigned slot = 0; slot < ALARM_LIMIT; ++slot) count += alarm_exists(&ui->alarms.slots[slot]);
        return count;
    }
    case UI_PROMPTS: {
        unsigned count = 2;
        for (unsigned slot = 0; slot < PROMPT_LIMIT; ++slot) count += ui->prompts.slots[slot].days != 0;
        return count;
    }
    case UI_CLOCK_SETTINGS: case UI_ALBUM_SETTINGS: case UI_LAYOUT: return 4;
    case UI_RESTART: case UI_SHUTDOWN: case UI_REMINDER: return 2;
    case UI_GALLERY: return ui->gallery_confirm ? 2 : 1;
    default: return 1;
    }
}

static const char *enabled(unsigned value)
{
    return value ? "开启" : "关闭";
}

static const char *with_unit(char *buffer, size_t capacity, unsigned value, const char *unit)
{
    snprintf(buffer, capacity, "%u %s", value, unit);
    return buffer;
}

bool ui_is_play_timer(const Ui *ui, unsigned index)
{
    if (ui->screen == UI_RADIO) return ui->radio_catalog->count && index == ui->radio_catalog->count;
    return ui->screen == UI_LOCAL && ui->music_catalog && ui->music_catalog->count && index == ui->music_catalog->count + 2;
}

static unsigned timer_remaining(uint64_t until, uint64_t now)
{
    return until > now ? (unsigned)((until - now + 59999) / 60000) : 0;
}

const char *ui_play_timer_label(const Ui *ui, char *buffer, size_t capacity)
{
    if (!ui->play_timer) return "关闭";
    if (!ui->play_until) return with_unit(buffer, capacity, play_timer_minutes[ui->play_timer], "分钟");
    snprintf(buffer, capacity, "剩余 %u 分钟", ui_play_remaining_minutes(ui));
    return buffer;
}

unsigned ui_play_remaining_minutes(const Ui *ui)
{
    return timer_remaining(ui->play_until, ui->now);
}

const char *ui_standby_playback_title(const Ui *ui)
{
    if (ui->screen != UI_STANDBY_CLOCK && ui->screen != UI_STANDBY_PHOTO) return NULL;
    if (ui->return_screen == UI_RADIO && ui->radio != RADIO_STOPPED) {
        const RadioStation *station = ui_radio_station(ui);
        return station ? station->name : NULL;
    }
    if (ui->return_screen == UI_LOCAL && ui_music_playing(ui) && ui->music_catalog &&
        ui->music_track < ui->music_catalog->count) return ui->music_catalog->titles[ui->music_track];
    return NULL;
}

UiChoice ui_choice(const Ui *ui, unsigned index, char *buffer, size_t capacity)
{
    if (index >= ui_count(ui)) return (UiChoice){0};
    if (ui_is_play_timer(ui, index)) return (UiChoice){"定时停止", NULL, ICON_CLOCK, ui->screen};
    const UiPrefs *p = &ui->prefs;
    switch (ui->screen) {
    case UI_HOME: return home[index];
    case UI_SETTINGS: return settings[index];
    case UI_RADIO:
        if (index < ui->radio_catalog->count) return (UiChoice){ui->radio_catalog->stations[index].name, NULL, ICON_RADIO, UI_RADIO};
        return back;
    case UI_LOCAL:
        if (ui->music_catalog) {
            if (index < ui->music_catalog->count) {
                return (UiChoice){ui->music_catalog->titles[index], NULL, ICON_MUSIC, UI_LOCAL};
            }
            if (index == ui->music_catalog->count) return (UiChoice){.label = "重新扫描", .target = UI_LOCAL};
            if (index < ui_count(ui) - 1) return (UiChoice){"播放方式", NULL, ICON_SETTINGS, UI_LOCAL};
        }
        return back;
    case UI_STANDBY_SETTINGS:
        if (index == 0) return (UiChoice){.label = "待机内容", .value = p->standby_photo ? "相册" : "时钟"};
        if (index == 1) {
            const unsigned seconds = standby_seconds[p->standby_delay];
            return (UiChoice){.label = "等待时间", .value = seconds ? with_unit(buffer, capacity, seconds, "秒") : "关闭"};
        }
        break;
    case UI_CLOCK_SETTINGS:
        if (index == 0) return (UiChoice){.label = "表盘", .value = p->analog ? "指针钟" : "数字钟"};
        if (index == 1) return (UiChoice){.label = "数字时制", .value = p->hours12 ? "12 小时" : "24 小时"};
        if (index == 2) return (UiChoice){.label = "显示秒", .value = enabled(p->seconds)};
        break;
    case UI_ALBUM_SETTINGS:
        if (index == 0) return (UiChoice){.label = "播放方式", .value = p->album_rotate ? "轮播" : "固定显示"};
        if (index == 1) return p->album_rotate
            ? (UiChoice){.label = "播放间隔", .value = with_unit(buffer, capacity, ui_album_intervals[p->album_interval], "秒")}
            : (UiChoice){.label = "固定图片", .value = fixed_photo_name(ui)};
        if (index == 2) return (UiChoice){.label = "相册亮度", .value = with_unit(buffer, capacity, p->album_brightness, "%")};
        break;
    case UI_CHIME:
        if (index == 0) return (UiChoice){.label = "报时方式", .value = chime_labels[p->chime]};
        if (index == 1) return (UiChoice){.label = "试听报时", .value = p->chime ? NULL : "关闭"};
        break;
    case UI_ALARMS: {
        if (index == 0) return (UiChoice){.label = "总开关", .value = enabled(p->alarms)};
        if (index == ui_count(ui) - 2) return (UiChoice){.label = "闹钟音量",
            .value = with_unit(buffer, capacity, ui->alarm_volume, "%"), .target = UI_ALARM_VOLUME};
        const int slot = ui_reminder_slot(ui, UI_ALARMS, index);
        if (slot >= 0) {
            const Alarm *alarm = &ui->alarms.slots[slot];
            snprintf(buffer, capacity, "%02u:%02u %s", (unsigned)alarm->hour, (unsigned)alarm->minute,
                     enabled(alarm->enabled));
            return (UiChoice){.label = alarm->name, .value = buffer};
        }
        break;
    }
    case UI_PROMPTS: {
        if (index == 0) return (UiChoice){.label = "总开关", .value = enabled(p->prompts)};
        const int slot = ui_reminder_slot(ui, UI_PROMPTS, index);
        if (slot >= 0) {
            const Prompt *prompt = &ui->prompts.slots[slot];
            snprintf(buffer, capacity, "%02u:%02u %s", (unsigned)prompt->start / 60,
                     (unsigned)prompt->start % 60, enabled(prompt->enabled));
            return (UiChoice){.label = prompt->text, .value = buffer};
        }
        break;
    }
    case UI_LAYOUT:
        if (index < ARRAY_COUNT(layout_labels)) return (UiChoice){.label = layout_labels[index], .value = p->layout == index ? "当前" : NULL};
        break;
    case UI_REMINDER:
        return (UiChoice){.label = index ? "返回" : (ui_reminder_enabled(ui) ? "关闭" : "开启")};
    case UI_GALLERY:
        if (ui->gallery_confirm) return (UiChoice){.label = index ? "取消" : "确认"};
        break;
    case UI_RESTART: case UI_SHUTDOWN:
        return (UiChoice){.label = index ? "确认" : "取消"};
    default: break;
    }
    return back;
}

const char *ui_reminder_text(const Ui *ui)
{
    return ui->reminder_source == UI_ALARMS ? ui->alarms.slots[ui->reminder_slot].name
                                            : ui->prompts.slots[ui->reminder_slot].text;
}

bool ui_reminder_enabled(const Ui *ui)
{
    return ui->reminder_source == UI_ALARMS ? ui->alarms.slots[ui->reminder_slot].enabled
                                            : ui->prompts.slots[ui->reminder_slot].enabled;
}

bool ui_prompt_preview_available(const Ui *ui)
{
    return !ui->alarm_until && ui->screen == UI_REMINDER && ui->reminder_source == UI_PROMPTS &&
           ui->prompts.slots[ui->reminder_slot].text[0];
}

void ui_prompt_preview_feedback(Ui *ui, bool active)
{
    if (ui->prompt_preview_active == active) return;
    ui->prompt_preview_active = active;
    ++ui->draw_revision;
}

int ui_reminder_slot(const Ui *ui, UiScreen screen, unsigned index)
{
    if (index == 0) return -1;
    const unsigned limit = screen == UI_ALARMS ? ALARM_LIMIT : PROMPT_LIMIT;
    for (unsigned slot = 0; slot < limit; ++slot) {
        const bool used = screen == UI_ALARMS ? alarm_exists(&ui->alarms.slots[slot]) : ui->prompts.slots[slot].days != 0;
        if (used && --index == 0) return (int)slot;
    }
    return -1;
}

void ui_alarm_update(Ui *ui, const AlarmList *list)
{
    ui->alarms = *list;
    if (ui->snooze_until && !list->slots[ui->snoozed_slot].enabled) ui->snooze_until = 0;
    if (ui->screen == UI_ALARMS && ui->focus >= ui_count(ui)) ui->focus = ui_count(ui) - 1;
    if (ui->screen == UI_REMINDER && ui->reminder_source == UI_ALARMS && !alarm_exists(&list->slots[ui->reminder_slot])) {
        show(ui, UI_ALARMS, 0);
    }
    ++ui->draw_revision;
}

void ui_prompt_update(Ui *ui, const PromptList *list)
{
    ui->prompts = *list;
    if (ui->screen == UI_PROMPTS && ui->focus >= ui_count(ui)) ui->focus = ui_count(ui) - 1;
    if (ui->screen == UI_REMINDER && ui->reminder_source == UI_PROMPTS && !list->slots[ui->reminder_slot].days) {
        show(ui, UI_PROMPTS, 0);
    }
    ++ui->draw_revision;
}

void ui_reminder_next(Ui *ui, AlarmOccurrence alarm, AlarmOccurrence prompt)
{
    if (ui->next_alarm.at == alarm.at && ui->next_alarm.slot == alarm.slot &&
        ui->next_prompt.at == prompt.at && ui->next_prompt.slot == prompt.slot) return;
    ui->next_alarm = alarm;
    ui->next_prompt = prompt;
    ++ui->draw_revision;
}

static void clear_play_timer(Ui *ui)
{
    ui->play_timer = 0;
    ui->play_until = 0;
}

static void stop_radio(Ui *ui)
{
    ui->radio = RADIO_STOPPED;
    ++ui->radio_epoch;
    clear_play_timer(ui);
    ++ui->draw_revision;
}

static void stop_music(Ui *ui)
{
    ui->music = MUSIC_STOPPED;
    ++ui->music_epoch;
    clear_play_timer(ui);
    ++ui->draw_revision;
}

void ui_alarm_ring(Ui *ui, const Alarm *alarm, unsigned slot)
{
    if (ui->radio != RADIO_STOPPED) stop_radio(ui);
    if (ui_music_playing(ui)) stop_music(ui);
    clear_play_timer(ui);
    ui->alarm_preview_until = 0;
    ui->voice_active = false;
    ui->voice_action = UI_VOICE_NONE;
    set_dialogue(ui, AI_IDLE);
    ui->voice_code[0] = 0;
    ui->captions.user[0] = ui->captions.assistant[0] = 0;
    ui->volume_overlay = false;
    ui->chime_preview = false;
    ui->ringing_alarm = *alarm;
    ui->ringing_slot = slot;
    ui->alarm_until = ui->now + 60000;
    ++ui->draw_revision;
}

static void stop_alarm(Ui *ui)
{
    ui->alarm_until = 0;
    ui->idle_since = ui->now;
    ++ui->draw_revision;
}

unsigned ui_backlight(const Ui *ui)
{
    if (ui->screen == UI_OFF) return 0;
    if (ui->alarm_until) return ui->prefs.brightness;
    if (ui->screen == UI_BRIGHTNESS || ui->screen == UI_ALBUM_BRIGHTNESS) return ui->level;
    if (ui->screen == UI_STANDBY_CLOCK) return ui->prefs.brightness * 3 / 4;
    if (ui->screen == UI_STANDBY_PHOTO) return ui->prefs.album_brightness;
    return ui->prefs.brightness;
}

unsigned ui_volume(const Ui *ui)
{
    return ui->screen == UI_VOLUME || ui->volume_overlay ? ui->level : ui->prefs.volume;
}

unsigned ui_alarm_audio_level(const Ui *ui)
{
    if (ui->alarm_until) return ui->alarm_volume;
    return ui->alarm_preview_until ? ui->level : 0;
}

bool ui_quick_volume_available(const Ui *ui)
{
    return !ui->alarm_until && (ui->screen == UI_RADIO || ui->screen == UI_AI || ui->screen == UI_LOCAL ||
           ((ui->screen == UI_STANDBY_CLOCK || ui->screen == UI_STANDBY_PHOTO) &&
            ((ui->return_screen == UI_RADIO && ui->radio != RADIO_STOPPED) ||
             (ui->return_screen == UI_LOCAL && ui_music_playing(ui)))));
}

bool ui_top_hold_available(const Ui *ui)
{
    return ui_prompt_preview_available(ui) || ui_quick_volume_available(ui) ||
           (!ui->alarm_until && (ui->screen == UI_ALARM_VOLUME ||
            (ui->screen == UI_GALLERY && !ui->picking_photo && !ui->gallery_confirm)));
}

bool ui_eyes_animated(const Ui *ui)
{
    if (ui->screen != UI_AI || ui->volume_overlay || ui->alarm_until) return false;
    switch (ui->dialogue) {
    case AI_IDLE: return ui->eye_idle_at != 0 && ui->now >= ui->eye_idle_at;
    case AI_CONNECTING: return ui->now - ui->dialogue_at <= UI_EYE_WAKE_MS;
    case AI_REPLY: return ui->now - ui->dialogue_at < UI_EYE_REPLY_MS;
    case AI_LISTEN: case AI_THINK: return true;
    default: return false;
    }
}

static unsigned wrapped(unsigned index, unsigned count, int direction)
{
    return direction < 0 ? (index + count - 1) % count : (index + 1) % count;
}

static void to_settings(Ui *ui, UiScreen from)
{
    for (unsigned i = 0; i < ARRAY_COUNT(settings); ++i) {
        if (settings[i].target == from) {
            show(ui, UI_SETTINGS, i);
            return;
        }
    }
    show(ui, UI_SETTINGS, 0);
}

static void web_code(Ui *ui)
{
    unsigned previous = ui->web_code;
    do {
        ui->random ^= ui->random << 13;
        ui->random ^= ui->random >> 17;
        ui->random ^= ui->random << 5;
        ui->web_code = 100000 + ui->random % 900000;
    } while (ui->web_code == previous);
    ui->web_expires = ui->now + 60000;
    ++ui->draw_revision;
}

static void enter_display(Ui *ui, UiScreen screen)
{
    ui->return_screen = ui->screen;
    ui->return_focus = ui->focus;
    show(ui, screen, 0);
    if (screen == UI_STANDBY_PHOTO) {
        ui->photo = fixed_photo(ui);
        ui->photo_deadline = ui->now + ui_album_intervals[ui->prefs.album_interval] * 1000;
    }
}

static void start_radio(Ui *ui)
{
    ui->radio = ui->signal ? RADIO_CONNECTING : RADIO_OFFLINE;
    ++ui->radio_epoch;
    ++ui->draw_revision;
}

static void start_play_timer(Ui *ui)
{
    if (!ui->play_until && ui->play_timer) ui->play_until = ui->now + play_timer_minutes[ui->play_timer] * 60000ULL;
}

static void change_play_timer(Ui *ui)
{
    ui->play_timer = (ui->play_timer + 1) % ARRAY_COUNT(play_timer_minutes);
    ui->play_until = 0;
    if (ui->radio != RADIO_STOPPED || ui_music_playing(ui)) start_play_timer(ui);
    ++ui->draw_revision;
}

bool ui_music_page(const Ui *ui)
{
    return ui->screen == UI_LOCAL ||
           ((ui->screen == UI_STANDBY_CLOCK || ui->screen == UI_STANDBY_PHOTO) && ui->return_screen == UI_LOCAL);
}

bool ui_music_playing(const Ui *ui)
{
    return ui->music == MUSIC_STARTING || ui->music == MUSIC_PLAYING;
}

const char *ui_music_mode_label(const Ui *ui)
{
    return music_modes[ui->music_prefs.mode];
}

static void scan_music(Ui *ui)
{
    clear_play_timer(ui);
    if (++ui->music_session == 0) ++ui->music_session;
    ++ui->music_epoch;
    ui->music_catalog = NULL;
    ui->music = MUSIC_STOPPED;
    show(ui, UI_LOCAL, 0);
}

const RadioStation *ui_radio_station(const Ui *ui)
{
    return ui->radio_station < ui->radio_catalog->count ? &ui->radio_catalog->stations[ui->radio_station] : NULL;
}

void ui_radio_catalog(Ui *ui, const RadioCatalog *catalog)
{
    const bool returning = (ui->screen == UI_STANDBY_CLOCK || ui->screen == UI_STANDBY_PHOTO) &&
                           ui->return_screen == UI_RADIO;
    ui->radio_catalog = catalog;
    ui->radio_station = 0;
    bool remembered = false;
    for (unsigned i = 0; i < catalog->count; ++i) {
        const uint32_t id = catalog->stations[i].id;
        if (id == ui->radio_station_id) ui->radio_station = i;
        if (id == ui->radio_last_id) remembered = true;
    }
    if (!remembered) ui->radio_last_id = 0;
    const RadioStation *selected = ui_radio_station(ui);
    ui->radio_station_id = selected ? selected->id : 0;
    if (ui->radio != RADIO_STOPPED) {
        stop_radio(ui);
        ui->volume_overlay = false;
    }
    if (!catalog->count && (ui->screen == UI_RADIO || returning)) clear_play_timer(ui);
    if (ui->screen == UI_RADIO) {
        ui->focus = ui->radio_station;
        ui->carousel_step = 0;
    }
    if (returning) ui->return_focus = ui->radio_station;
    ++ui->draw_revision;
}

void ui_music_catalog(Ui *ui, const MusicCatalog *catalog)
{
    const bool first = ui->music_catalog == NULL;
    ui->music_catalog = catalog;
    const unsigned last = catalog->count ? catalog->count + 3 : 1;
    unsigned initial = 0;
    if (first && ui->music_prefs.last_track_id) {
        for (unsigned i = 0; i < catalog->count; ++i) {
            if (catalog->ids[i] != ui->music_prefs.last_track_id) continue;
            initial = i;
            break;
        }
    }
    if (ui->screen == UI_LOCAL) {
        if (first || ui->focus > last) ui->focus = initial;
        ui->carousel_step = 0;
    } else if (ui_music_page(ui) && (first || ui->return_focus > last)) ui->return_focus = initial;
    ++ui->draw_revision;
}

void ui_music_feedback(Ui *ui, MusicPlayback state)
{
    if (!ui_music_playing(ui) || state == ui->music) return;
    const unsigned count = ui->music_catalog ? ui->music_catalog->count : 0;
    if ((state == MUSIC_PLAYING || state == MUSIC_FINISHED) && ui->music_track < count) {
        const uint32_t id = ui->music_catalog->ids[ui->music_track];
        if (id && id != ui->music_prefs.last_track_id) {
            ui->music_prefs.last_track_id = id;
            ++ui->music_prefs_revision;
        }
    }
    if (state == MUSIC_FINISHED) {
        state = MUSIC_STOPPED;
        unsigned next = ui->music_prefs.mode == MUSIC_LOOP_ONE ? ui->music_track : ui->music_track + 1;
        if (next == count && ui->music_prefs.mode == MUSIC_LOOP_LIST) next = 0;
        if (next < count) {
            if (ui->screen == UI_LOCAL) {
                if (ui->focus == ui->music_track) {
                    ui->focus = next;
                    ui->carousel_step = 0;
                }
            } else if (ui_music_page(ui) && ui->return_focus == ui->music_track) {
                ui->return_focus = next;
            }
            ui->music_track = next;
            ++ui->music_epoch;
            state = MUSIC_STARTING;
        }
    }
    ui->music = state;
    if (!ui_music_playing(ui)) clear_play_timer(ui);
    ++ui->draw_revision;
}

void ui_radio_feedback(Ui *ui, uint32_t epoch, UiRadio state)
{
    if (epoch != ui->radio_epoch || ui->radio == RADIO_STOPPED || ui->radio == RADIO_OFFLINE ||
        state == ui->radio || state == RADIO_STOPPED || state == RADIO_OFFLINE) return;
    ui->radio = state;
    if (state == RADIO_ONLINE) ui->radio_last_id = ui->radio_station_id;
    ++ui->draw_revision;
}

void ui_set_signal(Ui *ui, unsigned signal)
{
    if (signal > 3 || signal == ui->signal) return;
    ui->signal = (uint8_t)signal;
    if (ui->radio != RADIO_STOPPED && (!signal || ui->radio == RADIO_OFFLINE)) start_radio(ui);
    ++ui->draw_revision;
}

void ui_voice_feedback(Ui *ui, uint32_t session, UiDialogue state, const char *code)
{
    if (ui->screen != UI_AI || !ui->voice_active || session != ui->voice_session) return;
    if (ui->dialogue == state && strcmp(ui->voice_code, code) == 0) return;
    set_dialogue(ui, state);
    snprintf(ui->voice_code, sizeof(ui->voice_code), "%s", code);
    if (state == AI_IDLE || state == AI_ERROR || state == AI_OFFLINE) {
        ui->voice_active = false;
        ui->idle_since = ui->now;
    }
    ++ui->draw_revision;
}

void ui_voice_captions(Ui *ui, uint32_t session, const UiVoiceCaptions *captions)
{
    if (ui->screen != UI_AI || !ui->voice_active || session != ui->voice_session) return;
    if (strcmp(ui->captions.user, captions->user) != 0) {
        memcpy(ui->captions.user, captions->user, sizeof(ui->captions.user));
        ui->user_caption_at = ui->now;
        ++ui->draw_revision;
    }
    if (strcmp(ui->captions.assistant, captions->assistant) != 0) {
        memcpy(ui->captions.assistant, captions->assistant, sizeof(ui->captions.assistant));
        ui->assistant_caption_at = ui->now;
        ++ui->draw_revision;
    }
}

static void activate_menu(Ui *ui)
{
    if (ui_is_play_timer(ui, ui->focus)) {
        change_play_timer(ui);
        return;
    }
    if (ui->screen == UI_RADIO) {
        if (ui->focus == ui_count(ui) - 1) {
            stop_radio(ui);
            show(ui, UI_HOME, 0);
        } else if (ui->radio != RADIO_STOPPED && ui->focus == (unsigned)ui->radio_station) {
            stop_radio(ui);
        } else {
            ui->radio_station = ui->focus;
            ui->radio_station_id = ui_radio_station(ui)->id;
            start_radio(ui);
            start_play_timer(ui);
        }
        return;
    }

    if (ui->screen == UI_LOCAL) {
        if (ui->focus == ui_count(ui) - 1) {
            stop_music(ui);
            show(ui, UI_HOME, 1);
        } else if (ui->focus == ui->music_catalog->count) {
            scan_music(ui);
        } else if (ui->focus > ui->music_catalog->count) {
            ui->music_prefs.mode = (ui->music_prefs.mode + 1) % MUSIC_MODE_COUNT;
            ++ui->music_prefs_revision;
            ++ui->draw_revision;
        } else {
            if (ui_music_playing(ui) && ui->music_track == ui->focus) stop_music(ui);
            else {
                ui->music = MUSIC_STARTING;
                ui->music_track = ui->focus;
                ++ui->music_epoch;
                ++ui->draw_revision;
                start_play_timer(ui);
            }
        }
        return;
    }
    UiScreen target = ui->screen == UI_HOME ? home[ui->focus].target : settings[ui->focus].target;
    if (target == UI_CLOCK) {
        enter_display(ui, target);
        return;
    }
    if (target == UI_LOCAL) {
        scan_music(ui);
        return;
    }
    if (target == UI_GALLERY) {
        ui->picking_photo = false;
        ui->photo = 0;
    }
    if (target == UI_WEB) web_code(ui);
    if (target == UI_BRIGHTNESS) ui->level = ui->prefs.brightness;
    if (target == UI_VOLUME) ui->level = ui->prefs.volume;
    unsigned focus = 0;
    if (target == UI_RADIO) focus = ui->radio_station;
    else if (target == UI_HOME) focus = 2;
    else if (target == UI_LAYOUT) focus = ui->prefs.layout;
    show(ui, target, focus);
}

static void adjust(uint8_t *value, int direction, int minimum)
{
    int next = *value + direction * 10;
    if (next < minimum) next = minimum;
    if (next > 100) next = 100;
    *value = (uint8_t)next;
}

static void change_settings(Ui *ui)
{
    UiPrefs *p = &ui->prefs;
    switch (ui->screen) {
    case UI_STANDBY_SETTINGS:
        if (ui->focus == 0) p->standby_photo ^= 1;
        else p->standby_delay = (p->standby_delay + 1) % ARRAY_COUNT(standby_seconds);
        break;
    case UI_CLOCK_SETTINGS:
        if (ui->focus == 0) p->analog ^= 1;
        else if (ui->focus == 1) p->hours12 ^= 1;
        else p->seconds ^= 1;
        break;
    case UI_ALBUM_SETTINGS:
        if (ui->focus == 0) p->album_rotate ^= 1;
        else if (ui->focus == 2) {
            ui->level = p->album_brightness;
            show(ui, UI_ALBUM_BRIGHTNESS, 0);
            return;
        }
        else if (p->album_rotate) p->album_interval = (p->album_interval + 1) % ARRAY_COUNT(ui_album_intervals);
        else {
            ui->picking_photo = true;
            ui->photo = fixed_photo(ui);
            show(ui, UI_GALLERY, 0);
            return;
        }
        break;
    case UI_CHIME:
        if (ui->focus == 1) {
            ui->chime_preview = p->chime != UI_CHIME_OFF;
            return;
        }
        p->chime = (p->chime + 1) % ARRAY_COUNT(chime_labels);
        break;
    case UI_ALARMS: case UI_PROMPTS:
        if (ui->screen == UI_ALARMS && ui->focus == ui_count(ui) - 2) {
            ui->level = ui->alarm_volume;
            show(ui, UI_ALARM_VOLUME, 0);
            return;
        }
        if (ui->focus) {
            ui->reminder_source = ui->screen;
            ui->reminder_slot = (unsigned)ui_reminder_slot(ui, ui->screen, ui->focus);
            ui->reminder_save_failed = false;
            show(ui, UI_REMINDER, 1);
            return;
        }
        if (ui->screen == UI_ALARMS) {
            p->alarms ^= 1;
            if (!p->alarms) ui->snooze_until = 0;
        } else p->prompts ^= 1;
        break;
    case UI_LAYOUT:
        p->layout = (uint8_t)ui->focus;
        to_settings(ui, UI_LAYOUT);
        break;
    default: return;
    }
    ++ui->prefs_revision;
    ++ui->draw_revision;
}

static void save_fixed_photo(Ui *ui)
{
    ui->fixed_album_id = ui_photo_id(ui);
    if (!ui->fixed_album_id) ui->prefs.fixed_photo = (uint8_t)ui->photo;
    ++ui->prefs_revision;
}

void ui_key(Ui *ui, UiKey key, uint64_t now)
{
    const bool was_ringing = ui->alarm_until != 0;
    ui_tick(ui, now);
    ui->idle_since = now;
    if (was_ringing) {
        if (ui->alarm_until && key == UI_NEXT) {
            ui->snoozed_alarm = ui->ringing_alarm;
            ui->snoozed_slot = ui->ringing_slot;
            ui->snooze_until = now + 5 * 60 * 1000;
            stop_alarm(ui);
        } else if (ui->alarm_until && (key == UI_CONFIRM || key == UI_CONFIRM_HOLD)) stop_alarm(ui);
        return;
    }
    if (ui->power != UI_NO_POWER_CHANGE || ui->screen == UI_SPLASH) return;
    if (key == UI_CONFIRM_HOLD) {
        if (ui_prompt_preview_available(ui)) {
            ui->prompt_preview_toggle = true;
        } else if (ui->screen == UI_ALARM_VOLUME) {
            ui->alarm_preview_until = ui->alarm_preview_until ? 0 : now + 3200;
            ++ui->draw_revision;
        } else if (ui->screen == UI_GALLERY && ui_top_hold_available(ui)) {
            ui->gallery_saved_until = 0;
            ui->gallery_confirm = true;
            ui->focus = 0;
            ++ui->draw_revision;
        } else if (ui_quick_volume_available(ui)) {
            if (ui->screen == UI_STANDBY_CLOCK || ui->screen == UI_STANDBY_PHOTO) {
                show(ui, ui->return_screen, ui->return_focus);
            }
            if (!ui->volume_overlay) {
                ui->level = ui->prefs.volume;
                ui->volume_overlay = true;
                ++ui->draw_revision;
            }
        }
        return;
    }
    const int direction = key == UI_PREVIOUS ? -1 : 1;
    if (ui->volume_overlay && (ui->screen == UI_RADIO || ui->screen == UI_AI || ui->screen == UI_LOCAL)) {
        if (key == UI_CONFIRM) {
            if (ui->prefs.volume != ui->level) {
                ui->prefs.volume = ui->level;
                ++ui->prefs_revision;
            }
            ui->volume_overlay = false;
        } else adjust(&ui->level, direction, 0);
        ++ui->draw_revision;
        return;
    }
    switch (ui->screen) {
    case UI_CLOCK: case UI_STANDBY_CLOCK: case UI_STANDBY_PHOTO:
        show(ui, ui->return_screen, ui->return_focus);
        return;
    case UI_ALARM_VOLUME:
        if (key == UI_CONFIRM) {
            ui->alarm_volume = ui->level;
            show(ui, UI_ALARMS, 0);
            ui->focus = ui_count(ui) - 2;
        } else {
            adjust(&ui->level, direction, UI_ALARM_VOLUME_MIN);
            ++ui->draw_revision;
        }
        return;
    case UI_BRIGHTNESS: case UI_VOLUME: case UI_ALBUM_BRIGHTNESS:
        if (key == UI_CONFIRM) {
            if (ui->screen == UI_BRIGHTNESS) ui->prefs.brightness = ui->level;
            else if (ui->screen == UI_VOLUME) ui->prefs.volume = ui->level;
            else ui->prefs.album_brightness = ui->level;
            ++ui->prefs_revision;
            if (ui->screen == UI_ALBUM_BRIGHTNESS) show(ui, UI_ALBUM_SETTINGS, 2);
            else to_settings(ui, ui->screen);
        } else {
            adjust(&ui->level, direction, ui->screen == UI_VOLUME ? 0 : 10);
            ++ui->draw_revision;
        }
        return;
    case UI_GALLERY:
        if (ui->gallery_confirm) {
            if (key == UI_CONFIRM) {
                if (!ui->focus) {
                    save_fixed_photo(ui);
                    ui->prefs = ui_fixed_standby_prefs(&ui->prefs);
                    ui->gallery_saved_until = now + 1800;
                }
                ui->gallery_confirm = false;
                ui->focus = 0;
            } else {
                ui->focus ^= 1;
            }
            ++ui->draw_revision;
        } else if (key != UI_CONFIRM) {
            ui->photo = wrapped(ui->photo, ui_photo_count(ui), direction);
            ui->gallery_saved_until = 0;
            ++ui->draw_revision;
        } else if (ui->picking_photo) {
            save_fixed_photo(ui);
            ui->picking_photo = false;
            show(ui, UI_ALBUM_SETTINGS, 1);
        } else show(ui, UI_HOME, 5);
        return;
    case UI_AI:
        if (key == UI_NEXT) {
            if (ui->voice_active) ui->voice_action = UI_VOICE_CANCEL;
            ui->voice_active = false;
            set_dialogue(ui, AI_IDLE);
            ui->voice_code[0] = 0;
            ui->captions.user[0] = ui->captions.assistant[0] = 0;
            show(ui, UI_HOME, 4);
        } else if (key == UI_CONFIRM) {
            if (ui->voice_active && ui->dialogue == AI_LISTEN) {
                ui->voice_action = UI_VOICE_FINISH;
            } else if (ui->voice_active) {
                ui->voice_action = UI_VOICE_CANCEL;
                ui->voice_active = false;
                set_dialogue(ui, AI_IDLE);
            } else if (ui->signal) {
                if (++ui->voice_session == 0) ++ui->voice_session;
                ui->voice_action = UI_VOICE_START;
                ui->voice_active = true;
                set_dialogue(ui, AI_CONNECTING);
                ui->captions.user[0] = ui->captions.assistant[0] = 0;
            } else {
                set_dialogue(ui, AI_OFFLINE);
            }
            ui->voice_code[0] = 0;
            ++ui->draw_revision;
        }
        return;
    case UI_WIFI: case UI_WEB:
        if (key == UI_CONFIRM) {
            ui->web_code = 0;
            ui->web_expires = 0;
            to_settings(ui, ui->screen);
        }
        return;
    case UI_REMINDER:
        if (key != UI_CONFIRM) {
            ui->focus ^= 1;
            ui->reminder_save_failed = false;
            ++ui->draw_revision;
        } else if (!ui->focus) {
            ui->reminder_toggle = true;
        } else {
            unsigned index = 1;
            const unsigned limit = ui->reminder_source == UI_ALARMS ? ALARM_LIMIT : PROMPT_LIMIT;
            for (; index <= limit; ++index) {
                if (ui_reminder_slot(ui, ui->reminder_source, index) == (int)ui->reminder_slot) break;
            }
            show(ui, ui->reminder_source, index <= limit ? index : 0);
        }
        return;
    case UI_OFF: return;
    default: break;
    }

    unsigned count = ui_count(ui);
    if (key != UI_CONFIRM) {
        ui->focus = wrapped(ui->focus, count, direction);
        if (ui_is_menu(ui->screen) &&
            (ui->screen == UI_RADIO || ui->screen == UI_LOCAL || ui->prefs.layout == UI_CAROUSEL) && count > 1) {
            ui->carousel_step = (int8_t)direction;
            ui->carousel_started = now;
        }
        ++ui->draw_revision;
    } else if (ui_is_menu(ui->screen)) activate_menu(ui);
    else if (ui->screen == UI_RESTART || ui->screen == UI_SHUTDOWN) {
        if (ui->focus == 0) to_settings(ui, ui->screen);
        else {
            ui->power = ui->screen == UI_RESTART ? UI_POWER_RESTART : UI_POWER_SLEEP;
            show(ui, UI_OFF, 0);
        }
    } else if (ui->focus == count - 1) to_settings(ui, ui->screen);
    else change_settings(ui);
}

static bool caption_page_changed(const char *text, uint64_t since, uint64_t before, uint64_t now)
{
    const uint64_t page = (now - since) / UI_VOICE_PAGE_MS;
    // Every full two-line page fits at least twenty characters.
    return page != (before - since) / UI_VOICE_PAGE_MS && page * 20 < strlen(text);
}

void ui_tick(Ui *ui, uint64_t now)
{
    if (ui->screen == UI_AI &&
        (caption_page_changed(ui->captions.user, ui->user_caption_at, ui->now, now) ||
         caption_page_changed(ui->captions.assistant, ui->assistant_caption_at, ui->now, now))) {
        ++ui->draw_revision;
    }
    const uint64_t previous = ui->now;
    ui->now = now;
    if (ui->alarm_until) {
        if (now >= ui->alarm_until) stop_alarm(ui);
        return;
    }
    if (ui->alarm_preview_until && now >= ui->alarm_preview_until) {
        ui->alarm_preview_until = 0;
        ++ui->draw_revision;
    }
    if (ui->play_until) {
        if (now >= ui->play_until) {
            if (ui->radio != RADIO_STOPPED) stop_radio(ui);
            else if (ui_music_playing(ui)) stop_music(ui);
            else clear_play_timer(ui);
        } else if (timer_remaining(ui->play_until, now) != timer_remaining(ui->play_until, previous)) {
            ++ui->draw_revision;
        }
    }
    if (ui->screen == UI_AI && ui->dialogue == AI_IDLE && ui->eye_idle_at &&
        now >= ui->eye_idle_at && now - ui->eye_idle_at >= UI_EYE_IDLE_MS) {
        schedule_idle_eyes(ui);
        ++ui->draw_revision;
    } else if (ui->screen == UI_AI && ui->dialogue == AI_CONNECTING &&
               previous - ui->dialogue_at <= UI_EYE_WAKE_MS && now - ui->dialogue_at > UI_EYE_WAKE_MS) {
        ++ui->draw_revision;
    }
    if (ui->screen == UI_SPLASH && now >= ui->deadline) show(ui, UI_HOME, 0);
    if (ui->carousel_step && now - ui->carousel_started >= UI_CAROUSEL_MS) {
        ui->carousel_step = 0;
        ++ui->draw_revision;
    }
    if (ui->screen == UI_WEB && now >= ui->web_expires) web_code(ui);
    if (ui->gallery_saved_until && now >= ui->gallery_saved_until) {
        ui->gallery_saved_until = 0;
        ++ui->draw_revision;
    }
    if (ui->screen == UI_STANDBY_PHOTO && ui->prefs.album_rotate && now >= ui->photo_deadline) {
        ui->photo = wrapped(ui->photo, ui_photo_count(ui), 1);
        ui->photo_deadline = now + ui_album_intervals[ui->prefs.album_interval] * 1000;
        ++ui->draw_revision;
    }
    const uint64_t idle = (uint64_t)standby_seconds[ui->prefs.standby_delay] * 1000;
    if (idle && now - ui->idle_since >= idle && ui->screen != UI_OFF && ui->screen != UI_SPLASH &&
        ui->screen != UI_CLOCK && ui->screen != UI_STANDBY_CLOCK && ui->screen != UI_STANDBY_PHOTO &&
        ui->screen != UI_WEB && ui->screen != UI_WIFI && !ui->voice_active) {
        if (ui->screen == UI_AI) ui->volume_overlay = false;
        enter_display(ui, ui->prefs.standby_photo ? UI_STANDBY_PHOTO : UI_STANDBY_CLOCK);
    }
}
