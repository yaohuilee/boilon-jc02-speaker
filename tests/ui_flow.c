#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "render.h"
#include "ui.h"

static Ui ui;
static uint64_t now;
static const char *frames;
static const time_t sample_time = 1795431600;
static uint16_t pixels[LCD_WIDTH * LCD_HEIGHT];

static void wait_ms(unsigned milliseconds)
{
    now += milliseconds;
    ui_tick(&ui, now);
}

static void key(UiKey button)
{
    now += 50;
    ui_key(&ui, button, now);
}

static void label(const char *expected)
{
    char scratch[32];
    UiChoice selected = ui_choice(&ui, ui.focus, scratch, sizeof(scratch));
    assert(selected.label && strcmp(selected.label, expected) == 0);
}

static void find(const char *expected)
{
    for (unsigned i = 0; i < ui_count(&ui); ++i) {
        char scratch[32];
        UiChoice selected = ui_choice(&ui, ui.focus, scratch, sizeof(scratch));
        if (!strcmp(selected.label, expected)) return;
        key(UI_NEXT);
    }
    assert(!"unreachable choice");
}

static void open(const char *expected, UiScreen screen)
{
    find(expected);
    key(UI_CONFIRM);
    assert(ui.screen == screen);
}

static void snapshot(const char *name)
{
    UiDisplayData display = {.battery = 86};
    ui_render(pixels, &ui, sample_time, &display);
    if (!frames) return;
    char filename[256];
    snprintf(filename, sizeof(filename), "%s/%s.ppm", frames, name);
    FILE *file = fopen(filename, "wb");
    assert(file);
    fprintf(file, "P6\n%d %d\n255\n", LCD_WIDTH, LCD_HEIGHT);
    for (unsigned i = 0; i < LCD_WIDTH * LCD_HEIGHT; ++i) {
        unsigned p = pixels[i];
        uint8_t color[3] = {(uint8_t)((p >> 11) * 255 / 31), (uint8_t)(((p >> 5) & 63) * 255 / 63),
                            (uint8_t)((p & 31) * 255 / 31)};
        assert(fwrite(color, 1, sizeof(color), file) == sizeof(color));
    }
    fclose(file);
}

static void radio(void)
{
    open("收音机", UI_RADIO);
    label("经济之声");
    key(UI_CONFIRM);
    assert(ui.radio == RADIO_OFFLINE);
    ui_set_signal(&ui, 3);
    assert(ui.radio == RADIO_CONNECTING);
    wait_ms(1000);
    assert(ui.radio == RADIO_CONNECTING);
    uint32_t epoch = ui.radio_epoch;
    ui_radio_feedback(&ui, epoch, RADIO_ONLINE);
    assert(ui.radio == RADIO_ONLINE);
    snapshot("radio");
    key(UI_NEXT);
    assert(ui.radio_station == STATION_ECONOMY && ui.focus == STATION_CHINA &&
           ui.radio == RADIO_ONLINE && ui.carousel_step == 1 && ui.radio_epoch == epoch);
    label("中国之声");
    const unsigned saved_volume = ui.prefs.volume;
    const unsigned saved_revision = ui.prefs_revision;
    key(UI_CONFIRM_HOLD);
    assert(ui.volume_overlay && ui_volume(&ui) == saved_volume);
    key(UI_PREVIOUS);
    assert(ui_volume(&ui) == saved_volume - 10 && ui.prefs.volume == saved_volume);
    assert(ui.radio_station == STATION_ECONOMY && ui.focus == STATION_CHINA &&
           ui.radio == RADIO_ONLINE && ui.radio_epoch == epoch && ui.prefs_revision == saved_revision);
    snapshot("radio-volume");
    key(UI_CONFIRM);
    assert(!ui.volume_overlay && ui.prefs.volume == saved_volume - 10 &&
           ui.prefs_revision == saved_revision + 1 && ui.radio_epoch == epoch);
    key(UI_CONFIRM);
    assert(ui.radio_station == STATION_CHINA && ui.radio == RADIO_CONNECTING && ui.radio_epoch != epoch);
    ui_radio_feedback(&ui, epoch, RADIO_ONLINE);
    assert(ui.radio == RADIO_CONNECTING);
    epoch = ui.radio_epoch;
    ui_radio_feedback(&ui, epoch, RADIO_ONLINE);
    wait_ms(30000);
    assert(ui.screen == UI_STANDBY_CLOCK && ui_quick_volume_available(&ui));
    key(UI_CONFIRM_HOLD);
    assert(ui.screen == UI_RADIO && ui.volume_overlay && ui.focus == STATION_CHINA && ui.radio_epoch == epoch);
    key(UI_NEXT);
    wait_ms(30000);
    assert(ui.screen == UI_STANDBY_CLOCK && ui_volume(&ui) == saved_volume);
    key(UI_CONFIRM);
    assert(ui.screen == UI_RADIO && ui.volume_overlay);
    key(UI_CONFIRM);
    assert(!ui.volume_overlay && ui.prefs.volume == saved_volume && ui.radio_epoch == epoch);

    key(UI_NEXT);
    label("音乐之声");
    assert(ui.radio_station == STATION_CHINA && ui.radio_epoch == epoch);
    key(UI_CONFIRM);
    assert(ui.radio_station == STATION_MUSIC && ui.radio == RADIO_CONNECTING && ui.radio_epoch != epoch);
    epoch = ui.radio_epoch;
    ui_radio_feedback(&ui, epoch, RADIO_ONLINE);
    key(UI_CONFIRM);
    assert(ui.radio == RADIO_STOPPED);
    ui_radio_feedback(&ui, epoch, RADIO_ONLINE);
    assert(ui.radio == RADIO_STOPPED);
    key(UI_CONFIRM);
    epoch = ui.radio_epoch;
    ui_radio_feedback(&ui, epoch, RADIO_ONLINE);
    ui_set_signal(&ui, 0);
    assert(ui.radio == RADIO_OFFLINE && ui.radio_epoch != epoch);
    ui_set_signal(&ui, 3);
    assert(ui.radio == RADIO_CONNECTING && ui.radio_station == STATION_MUSIC);
    ui_radio_feedback(&ui, epoch, RADIO_ONLINE);
    assert(ui.radio == RADIO_CONNECTING);
    ui_radio_feedback(&ui, ui.radio_epoch, RADIO_BUFFERING);
    assert(ui.radio == RADIO_BUFFERING);
    open("返回", UI_HOME);
    open("收音机", UI_RADIO);
    label("音乐之声");
    open("返回", UI_HOME);
}

static void radio_catalog_navigation(void)
{
    const Ui saved = ui;
    const RadioCatalog custom = {.count = 2, .stations = {
        {51, "测试电台", "https://example.test/live.m3u8"},
        {3, "音乐之声", "https://example.test/music.m3u8"},
    }};
    ui_radio_catalog(&ui, &custom);
    open("收音机", UI_RADIO);
    assert(ui_count(&ui) == 4);
    label("音乐之声");
    key(UI_PREVIOUS);
    label("测试电台");
    key(UI_CONFIRM);
    assert(ui_radio_station(&ui)->id == 51);
    ui_radio_catalog(&ui, &(RadioCatalog){0});
    assert(ui_count(&ui) == 1 && ui.radio == RADIO_STOPPED && !ui_radio_station(&ui));
    open("返回", UI_HOME);
    ui = saved;
}

static void local_music(void)
{
    open("本地音乐", UI_LOCAL);
    assert(ui_music_page(&ui) && ui.music_session && ui_count(&ui) == 1);
    snapshot("music-scanning");
    MusicCatalog catalog = {.state = MUSIC_CARD_ERROR};
    ui_music_catalog(&ui, &catalog);
    label("重新扫描");
    const uint32_t first_session = ui.music_session;
    key(UI_CONFIRM);
    assert(ui.screen == UI_LOCAL && ui.music_session != first_session && !ui.music_catalog);
    catalog = (MusicCatalog){.state = MUSIC_READY, .count = 2, .ids = {17, 42},
                             .titles = {"第一首", "A longer song title"}};
    ui_music_catalog(&ui, &catalog);
    label("第一首");
    key(UI_CONFIRM);
    assert(ui_music_playing(&ui) && ui.music_track == 0);
    ui_music_feedback(&ui, MUSIC_PLAYING);
    const uint32_t epoch = ui.music_epoch;
    key(UI_NEXT);
    assert(ui.carousel_step == 1 && ui.music_epoch == epoch && ui.music_track == 0);
    snapshot("music-carousel");
    const unsigned volume = ui_volume(&ui);
    key(UI_CONFIRM_HOLD);
    key(UI_PREVIOUS);
    assert(ui.volume_overlay && ui_volume(&ui) + 10 == volume && ui.music_epoch == epoch);
    key(UI_NEXT);
    key(UI_CONFIRM);
    assert(!ui.volume_overlay && ui_volume(&ui) == volume && ui.music_epoch == epoch);
    key(UI_CONFIRM);
    assert(ui.music_track == 1 && ui.music_epoch != epoch && ui.music == MUSIC_STARTING);
    ui_music_feedback(&ui, MUSIC_PLAYING);
    wait_ms(30000);
    assert(ui_music_page(&ui) && ui.screen == UI_STANDBY_CLOCK && ui_music_playing(&ui));
    key(UI_CONFIRM_HOLD);
    assert(ui.screen == UI_LOCAL && ui.volume_overlay);
    key(UI_CONFIRM);
    key(UI_CONFIRM);
    assert(!ui_music_playing(&ui));
    key(UI_CONFIRM);
    ui_music_feedback(&ui, MUSIC_STOPPED);
    assert(!ui_music_playing(&ui));

    find("第一首");
    key(UI_CONFIRM);
    const uint32_t before_finish = ui.music_epoch;
    ui_music_feedback(&ui, MUSIC_FINISHED);
    assert(ui.music == MUSIC_STARTING && ui.music_track == 1 && ui.focus == 1 && ui.music_epoch != before_finish);
    ui_music_feedback(&ui, MUSIC_FINISHED);
    assert(ui.music == MUSIC_STOPPED && ui.music_track == 1);

    find("第一首");
    key(UI_CONFIRM);
    find("重新扫描");
    ui_music_feedback(&ui, MUSIC_FINISHED);
    assert(ui.music == MUSIC_STARTING && ui.music_track == 1);
    label("重新扫描");
    ui_music_feedback(&ui, MUSIC_FAILED);
    assert(ui.music == MUSIC_FAILED && ui.music_track == 1);

    find("第一首");
    key(UI_CONFIRM);
    wait_ms(30000);
    assert(ui.screen == UI_STANDBY_CLOCK && ui.return_focus == 0);
    ui_music_feedback(&ui, MUSIC_FINISHED);
    assert(ui.screen == UI_STANDBY_CLOCK && ui.return_focus == 1 && ui.music_track == 1);
    key(UI_CONFIRM);
    assert(ui.screen == UI_LOCAL && ui.focus == 1);
    key(UI_CONFIRM);
    assert(!ui_music_playing(&ui));
    ui_music_feedback(&ui, MUSIC_FINISHED);
    assert(!ui_music_playing(&ui));
    key(UI_CONFIRM);
    ui_alarm_ring(&ui, &(Alarm){7, 30, ALARM_DAILY, 1, "闹钟", 0}, 0);
    assert(ui.alarm_until && !ui_music_playing(&ui));
    key(UI_CONFIRM);

    find("播放方式");
    label("播放方式");
    assert(ui.music_prefs.mode == MUSIC_SEQUENCE);
    key(UI_CONFIRM);
    assert(ui.music_prefs.mode == MUSIC_LOOP_LIST);
    find("A longer song title");
    key(UI_CONFIRM);
    ui_music_feedback(&ui, MUSIC_PLAYING);
    assert(ui.music_prefs.last_track_id == 42);
    ui_music_feedback(&ui, MUSIC_FINISHED);
    assert(ui.music == MUSIC_STARTING && ui.music_track == 0 && ui.focus == 0);
    ui_music_feedback(&ui, MUSIC_PLAYING);
    const uint32_t before_mode_switch = ui.music_epoch;
    find("播放方式");
    key(UI_CONFIRM);
    assert(ui.music_prefs.mode == MUSIC_LOOP_ONE && ui.music_epoch == before_mode_switch && ui.music == MUSIC_PLAYING);
    snapshot("music-playback-mode");
    ui_music_feedback(&ui, MUSIC_FINISHED);
    assert(ui.music == MUSIC_STARTING && ui.music_track == 0 && ui.music_epoch != before_mode_switch);
    label("播放方式");
    find("第一首");
    key(UI_CONFIRM);
    assert(!ui_music_playing(&ui) && ui.music_prefs.last_track_id == 17);

    open("返回", UI_HOME);
    assert(!ui_music_page(&ui));
    open("本地音乐", UI_LOCAL);
    catalog = (MusicCatalog){.state = MUSIC_READY, .count = 3, .ids = {81, 42, 17},
                             .titles = {"New title", "第一首", "第一首"}};
    ui_music_catalog(&ui, &catalog);
    assert(ui.focus == 2 && ui.music_prefs.mode == MUSIC_LOOP_ONE && !ui_music_playing(&ui));
    open("重新扫描", UI_LOCAL);
    catalog.ids[2] = 99;
    ui_music_catalog(&ui, &catalog);
    assert(ui.focus == 0 && !ui_music_playing(&ui));
    open("返回", UI_HOME);
}

static void display_settings(void)
{
    open("屏幕亮度", UI_BRIGHTNESS);
    key(UI_PREVIOUS);
    assert(ui_backlight(&ui) == 90 && ui.prefs.brightness == 100);
    key(UI_CONFIRM);
    label("屏幕亮度");
    open("音量设置", UI_VOLUME);
    for (int i = 0; i < 6; ++i) key(UI_PREVIOUS);
    assert(ui.level == 0 && ui.prefs.volume == 50);
    key(UI_NEXT);
    assert(ui.level == 10);
    snapshot("volume");
    key(UI_CONFIRM);
    assert(ui.prefs.volume == 10);

    open("菜单布局", UI_LAYOUT);
    label("九宫格");
    open("四宫格", UI_SETTINGS);
    assert(ui.prefs.layout == UI_GRID4);
    open("菜单布局", UI_LAYOUT);
    open("跑马灯", UI_SETTINGS);
    key(UI_NEXT);
    assert(ui.carousel_step == 1);
    open("菜单布局", UI_LAYOUT);
    open("九宫格", UI_SETTINGS);
    snapshot("settings");

    open("时钟设置", UI_CLOCK_SETTINGS);
    key(UI_CONFIRM);
    key(UI_NEXT);
    key(UI_CONFIRM);
    key(UI_NEXT);
    key(UI_CONFIRM);
    assert(ui.prefs.analog && ui.prefs.hours12 && !ui.prefs.seconds);
    open("返回", UI_SETTINGS);
}

static void album_and_clock(void)
{
    open("相册设置", UI_ALBUM_SETTINGS);
    key(UI_CONFIRM);
    open("固定图片", UI_GALLERY);
    key(UI_PREVIOUS);
    assert(ui.photo == UI_PHOTO_COUNT - 1);
    key(UI_CONFIRM);
    assert(ui.screen == UI_ALBUM_SETTINGS && ui.prefs.fixed_photo == UI_PHOTO_COUNT - 1);
    open("相册亮度", UI_ALBUM_BRIGHTNESS);
    key(UI_PREVIOUS);
    assert(ui_backlight(&ui) == 40);
    key(UI_CONFIRM);
    open("返回", UI_SETTINGS);

    open("待机设置", UI_STANDBY_SETTINGS);
    key(UI_CONFIRM);
    open("返回", UI_SETTINGS);
    wait_ms(30000);
    assert(ui.screen == UI_STANDBY_PHOTO && ui_backlight(&ui) == 40);
    wait_ms(8000);
    assert(ui.photo == UI_PHOTO_COUNT - 1);
    key(UI_CONFIRM);
    assert(ui.screen == UI_SETTINGS);
    label("待机设置");

    open("待机设置", UI_STANDBY_SETTINGS);
    key(UI_CONFIRM);
    open("返回", UI_SETTINGS);
    wait_ms(30000);
    assert(ui.screen == UI_STANDBY_CLOCK && ui_backlight(&ui) == 67);
    key(UI_NEXT);
    assert(ui.screen == UI_SETTINGS);
}

static void uploaded_album(void)
{
    const AlbumCatalog photos = {.count = 2, .entries = {{123, "照片.png"}, {456, "动图.gif"}}};
    ui_album_update(&ui, &photos);
    assert(ui_photo_count(&ui) == UI_PHOTO_COUNT + 2);
    open("相册设置", UI_ALBUM_SETTINGS);
    open("固定图片", UI_GALLERY);
    key(UI_NEXT);
    assert(ui_photo_id(&ui) == 123);
    key(UI_CONFIRM);
    assert(ui.fixed_album_id == 123 && ui.prefs.fixed_photo == UI_PHOTO_COUNT - 1);
    open("返回", UI_SETTINGS);

    open("待机设置", UI_STANDBY_SETTINGS);
    key(UI_CONFIRM);
    open("返回", UI_SETTINGS);
    wait_ms(30000);
    assert(ui.screen == UI_STANDBY_PHOTO && ui_photo_id(&ui) == 123);
    wait_ms(8000);
    assert(ui_photo_id(&ui) == 123);
    const AlbumCatalog reordered = {.count = 2, .entries = {{456, "动图.gif"}, {123, "照片.png"}}};
    ui_album_update(&ui, &reordered);
    assert(ui_photo_id(&ui) == 123 && ui.photo == UI_PHOTO_COUNT + 1);
    const AlbumCatalog deleted = {.count = 1, .entries = {{456, "动图.gif"}}};
    ui_album_update(&ui, &deleted);
    assert(!ui_photo_id(&ui) && ui.photo == UI_PHOTO_COUNT - 1);

    key(UI_CONFIRM);
    open("相册设置", UI_ALBUM_SETTINGS);
    open("固定图片", UI_GALLERY);
    key(UI_CONFIRM);
    assert(!ui.fixed_album_id);
    find("播放方式");
    key(UI_CONFIRM);
    open("返回", UI_SETTINGS);
    wait_ms(30000);
    assert(ui.screen == UI_STANDBY_PHOTO && !ui_photo_id(&ui));
    wait_ms(8000);
    assert(ui_photo_id(&ui) == 456);
    wait_ms(8000);
    assert(ui.photo == 0);
    key(UI_CONFIRM);

    open("待机设置", UI_STANDBY_SETTINGS);
    key(UI_CONFIRM);
    open("返回", UI_SETTINGS);
    ui_album_update(&ui, &(AlbumCatalog){0});
}

static void gallery_shortcut(void)
{
    const Ui saved = ui;
    const AlbumCatalog photos = {.count = 1, .entries = {{123, "照片.png"}}};
    ui_album_update(&ui, &photos);
    open("返回", UI_HOME);
    open("相册", UI_GALLERY);
    assert(ui_top_hold_available(&ui));
    key(UI_PREVIOUS);
    assert(ui_photo_id(&ui) == 123);
    const unsigned revision = ui.prefs_revision;
    key(UI_CONFIRM_HOLD);
    assert(ui.gallery_confirm && !ui_top_hold_available(&ui));
    snapshot("gallery-standby-confirm");
    key(UI_NEXT);
    key(UI_CONFIRM);
    assert(!ui.gallery_confirm && ui.prefs_revision == revision && ui_photo_id(&ui) == 123);
    key(UI_CONFIRM_HOLD);
    key(UI_CONFIRM);
    assert(!ui.gallery_confirm && ui.gallery_saved_until && ui.photo == UI_PHOTO_COUNT &&
           ui.fixed_album_id == 123 && ui.prefs.standby_photo && !ui.prefs.album_rotate &&
           ui.prefs_revision == revision + 1);
    key(UI_CONFIRM);
    assert(ui.screen == UI_HOME);
    wait_ms(30000);
    assert(ui.screen == UI_STANDBY_PHOTO && ui_photo_id(&ui) == 123);
    ui = saved;
}

static void reminders_and_access(void)
{
    open("闹钟", UI_ALARMS);
    assert(ui_count(&ui) == 3);
    const AlarmList alarms = {.slots = {
        [2] = {7, 30, ALARM_DAILY, 1, "起床闹钟", 0},
        [4] = {9, 0, 0x1f, 0, "工作日", 0},
        [7] = {13, 45, 0, 1, "下午", 21000},
    }};
    ui_alarm_update(&ui, &alarms);
    assert(ui_count(&ui) == 6 && ui_reminder_slot(&ui, UI_ALARMS, 1) == 2 &&
           ui_reminder_slot(&ui, UI_ALARMS, 3) == 7);
    key(UI_CONFIRM);
    assert(ui.prefs.alarms);
    open("起床闹钟", UI_REMINDER);
    assert(!strcmp(ui_reminder_text(&ui), "起床闹钟"));
    snapshot("alarm-details");
    assert(ui.focus == 1 && ui_reminder_enabled(&ui));
    key(UI_PREVIOUS);
    key(UI_CONFIRM);
    assert(ui.reminder_toggle && ui.reminder_slot == 2 && ui.prefs.alarms);
    ui.reminder_toggle = false;
    AlarmList updated_alarms = alarms;
    updated_alarms.slots[2].enabled = 0;
    ui.snoozed_slot = 2;
    ui.snooze_until = now + 300000;
    ui_alarm_update(&ui, &updated_alarms);
    assert(!ui_reminder_enabled(&ui) && !ui.snooze_until && ui.prefs.alarms);
    key(UI_NEXT);
    key(UI_CONFIRM);
    label("起床闹钟");
    find("返回");
    snapshot("alarm-page-2");
    open("返回", UI_SETTINGS);
    open("语音提示", UI_PROMPTS);
    assert(ui_count(&ui) == 2);
    const PromptList prompts = {.slots = {
        [3] = {15 * 60, 18 * 60, 30, 0x1f, 1, "喝杯水，休息一会儿。"},
    }};
    ui_prompt_update(&ui, &prompts);
    assert(ui_count(&ui) == 3);
    key(UI_CONFIRM);
    open("喝杯水，休息一会儿。", UI_REMINDER);
    assert(ui.prefs.prompts && !strcmp(ui_reminder_text(&ui), "喝杯水，休息一会儿。"));
    snapshot("prompt-details");
    key(UI_NEXT);
    key(UI_CONFIRM);
    assert(ui.reminder_toggle && ui.reminder_slot == 3 && ui.prefs.prompts);
    ui.reminder_toggle = false;
    PromptList updated_prompts = prompts;
    updated_prompts.slots[3].enabled = 0;
    ui_prompt_update(&ui, &updated_prompts);
    assert(!ui_reminder_enabled(&ui) && ui.prefs.prompts);
    ui_set_signal(&ui, 0);
    assert(ui_top_hold_available(&ui) && ui_prompt_preview_available(&ui));
    const unsigned prefs_revision = ui.prefs_revision;
    key(UI_CONFIRM_HOLD);
    assert(ui.prompt_preview_toggle && !ui.reminder_toggle && ui.prefs_revision == prefs_revision);
    assert(!ui_reminder_enabled(&ui) && ui.prefs.prompts);
    ui.prompt_preview_toggle = false;
    ui_prompt_preview_feedback(&ui, true);
    snapshot("prompt-preview");
    ui_alarm_ring(&ui, &alarms.slots[2], 2);
    assert(!ui_prompt_preview_available(&ui));
    ui_prompt_preview_feedback(&ui, false);
    key(UI_CONFIRM);
    assert(ui.screen == UI_REMINDER && ui_prompt_preview_available(&ui));
    ui_set_signal(&ui, 3);
    key(UI_NEXT);
    key(UI_CONFIRM);
    label("喝杯水，休息一会儿。");
    open("返回", UI_SETTINGS);

    open("整点报时", UI_CHIME);
    open("试听报时", UI_CHIME);
    assert(!ui.chime_preview && ui.prefs.chime == UI_CHIME_OFF);
    key(UI_PREVIOUS);
    key(UI_CONFIRM);
    assert(ui.prefs.chime == UI_CHIME_VOICE);
    unsigned chime_revision = ui.prefs_revision;
    open("试听报时", UI_CHIME);
    assert(ui.chime_preview && ui.prefs_revision == chime_revision);
    ui.chime_preview = false;
    key(UI_PREVIOUS);
    key(UI_CONFIRM);
    assert(ui.prefs.chime == UI_CHIME_BELL);
    open("试听报时", UI_CHIME);
    assert(ui.chime_preview);
    ui.chime_preview = false;
    open("返回", UI_SETTINGS);

    open("配置网络", UI_WIFI);
    wait_ms(31000);
    assert(ui.screen == UI_WIFI);
    key(UI_CONFIRM);
    label("配置网络");
    open("Web 配置", UI_WEB);
    unsigned first = ui.web_code;
    assert(first >= 100000 && first <= 999999);
    wait_ms(60000);
    assert(ui.screen == UI_WEB && ui.web_code != first);
    key(UI_CONFIRM);
    assert(ui.screen == UI_SETTINGS && ui.web_code == 0);

    open("返回", UI_HOME);
    open("时钟", UI_CLOCK);
    assert(ui_backlight(&ui) == 90);
    snapshot("clock");
    key(UI_NEXT);
    assert(ui.screen == UI_HOME);
    label("时钟");
}

static void alarm_ring(void)
{
    Ui saved = ui;
    const Alarm alarm = {7, 30, ALARM_DAILY, 1, "起床闹钟", 0};
    ui.screen = UI_STANDBY_CLOCK;
    ui.return_screen = UI_RADIO;
    ui.radio = RADIO_ONLINE;
    const unsigned epoch = ui.radio_epoch;
    ui_alarm_ring(&ui, &alarm, 2);
    assert(ui.alarm_until && ui.radio == RADIO_STOPPED && ui.radio_epoch != epoch &&
           ui_backlight(&ui) == ui.prefs.brightness && !ui_quick_volume_available(&ui));
    snapshot("alarm-ringing");
    key(UI_NEXT);
    assert(!ui.alarm_until && ui.snooze_until == now + 300000 && ui.screen == UI_STANDBY_CLOCK);
    assert(!strcmp(ui.snoozed_alarm.name, alarm.name));
    ui_alarm_ring(&ui, &ui.snoozed_alarm, ui.snoozed_slot);
    key(UI_CONFIRM);
    assert(!ui.alarm_until && ui.screen == UI_STANDBY_CLOCK && ui_backlight(&ui) == ui.prefs.brightness * 3u / 4u);

    ui.screen = UI_AI;
    ui.voice_active = true;
    ui.dialogue = AI_REPLY;
    ui.volume_overlay = true;
    ui_alarm_ring(&ui, &alarm, 2);
    assert(!ui.voice_active && ui.dialogue == AI_IDLE && !ui.volume_overlay && !ui_eyes_animated(&ui));
    wait_ms(60000);
    assert(!ui.alarm_until && ui.screen == UI_AI);
    ui = saved;
    ui.now = ui.idle_since = now;
}

static void dialogue_and_power(void)
{
    open("小智 AI", UI_AI);
    const uint64_t idle_since = ui.idle_since;
    assert(!ui_eyes_animated(&ui) && ui.eye_idle_at > now && ui.eye_idle_at - now < 5000);
    wait_ms((unsigned)(ui.eye_idle_at - now));
    assert(ui_eyes_animated(&ui) && ui.idle_since == idle_since);
    static uint16_t full_frame[LCD_WIDTH * LCD_HEIGHT];
    const UiDisplayData display = {.battery = 86};
    ui_render(pixels, &ui, sample_time, &display);
    wait_ms(370);
    ui_render(full_frame, &ui, sample_time, &display);
    assert(memcmp(pixels, full_frame, sizeof(full_frame)) != 0);
    ui_render_eyes(pixels, &ui);
    assert(memcmp(pixels, full_frame, sizeof(full_frame)) == 0);
    wait_ms(UI_EYE_IDLE_MS - 370);
    assert(!ui_eyes_animated(&ui) && ui.eye_idle_at > now && ui.idle_since == idle_since);
    ui_set_signal(&ui, 0);
    key(UI_CONFIRM);
    assert(ui.dialogue == AI_OFFLINE && ui.voice_action == UI_VOICE_NONE);
    ui_set_signal(&ui, 3);
    key(UI_CONFIRM);
    uint32_t session = ui.voice_session;
    assert(ui.dialogue == AI_CONNECTING && ui.voice_active && ui.voice_action == UI_VOICE_START);
    assert(ui_eyes_animated(&ui));
    wait_ms(5000);
    assert(ui.dialogue == AI_CONNECTING && !ui_eyes_animated(&ui));
    ui_voice_feedback(&ui, session, AI_BINDING, "123456");
    assert(ui.dialogue == AI_BINDING && strcmp(ui.voice_code, "123456") == 0);
    ui_voice_feedback(&ui, session + 1, AI_REPLY, "");
    assert(ui.dialogue == AI_BINDING);
    ui_voice_feedback(&ui, session, AI_LISTEN, "");
    key(UI_CONFIRM);
    assert(ui.dialogue == AI_LISTEN && ui.voice_action == UI_VOICE_FINISH);
    ui_voice_feedback(&ui, session, AI_THINK, "");
    assert(ui.dialogue == AI_THINK);
    UiVoiceCaptions captions = {
        .user = "你好，今天武汉的天气怎么样？",
        .assistant = "可以，我来帮你看看今天的天气。出门前也记得看看晚上的温度和降雨情况。",
    };
    ui_voice_captions(&ui, session + 1, &captions);
    assert(!ui.captions.user[0]);
    ui_voice_captions(&ui, session, &captions);
    assert(strcmp(ui.captions.user, captions.user) == 0 &&
           strcmp(ui.captions.assistant, captions.assistant) == 0);
    const unsigned revision = ui.draw_revision;
    wait_ms(UI_VOICE_PAGE_MS);
    assert(ui.draw_revision > revision);
    ui_voice_feedback(&ui, session, AI_REPLY, "");
    assert(ui.dialogue == AI_REPLY && ui_eyes_animated(&ui));
    wait_ms(UI_EYE_REPLY_MS);
    assert(ui.dialogue == AI_REPLY && !ui_eyes_animated(&ui));
    snapshot("dialogue");
    ui.voice_action = UI_VOICE_NONE;
    ui_voice_feedback(&ui, session, AI_LISTEN, "");
    assert(ui.dialogue == AI_LISTEN && ui.voice_active && ui.voice_session == session &&
           ui.voice_action == UI_VOICE_NONE);
    assert(strcmp(ui.captions.assistant, captions.assistant) == 0);
    ui_voice_feedback(&ui, session, AI_THINK, "");
    ui_voice_feedback(&ui, session, AI_REPLY, "");
    assert(ui.dialogue == AI_REPLY && ui.voice_session == session);
    const unsigned saved_volume = ui.prefs.volume;
    const unsigned saved_revision = ui.prefs_revision;
    key(UI_CONFIRM_HOLD);
    assert(ui_quick_volume_available(&ui) && ui.volume_overlay && ui.dialogue == AI_REPLY);
    assert(!ui_eyes_animated(&ui));
    key(UI_PREVIOUS);
    assert(ui_volume(&ui) == saved_volume - 10 && ui.prefs.volume == saved_volume);
    key(UI_NEXT);
    assert(ui_volume(&ui) == saved_volume && ui.screen == UI_AI && ui.voice_action == UI_VOICE_NONE);
    key(UI_PREVIOUS);
    ui_voice_feedback(&ui, session, AI_LISTEN, "");
    key(UI_CONFIRM);
    assert(!ui.volume_overlay && ui.prefs.volume == saved_volume - 10 && ui.prefs_revision == saved_revision + 1);
    assert(ui.dialogue == AI_LISTEN && ui.voice_active && ui.voice_session == session &&
           ui.voice_action == UI_VOICE_NONE && strcmp(ui.captions.assistant, captions.assistant) == 0);
    ui_voice_feedback(&ui, session, AI_REPLY, "");
    key(UI_CONFIRM);
    assert(ui.dialogue == AI_IDLE && !ui.voice_active && ui.voice_action == UI_VOICE_CANCEL);
    key(UI_CONFIRM_HOLD);
    key(UI_NEXT);
    wait_ms(30000);
    assert(ui.screen == UI_STANDBY_CLOCK && !ui.volume_overlay && ui_volume(&ui) == saved_volume - 10);
    key(UI_CONFIRM);
    assert(ui.screen == UI_AI && ui.dialogue == AI_IDLE);
    key(UI_NEXT);
    assert(!ui.captions.user[0] && !ui.captions.assistant[0]);
    label("小智 AI");
    open("相册", UI_GALLERY);
    key(UI_NEXT);
    assert(ui.photo == 1);
    key(UI_CONFIRM);
    open("本地音乐", UI_LOCAL);
    key(UI_CONFIRM);
    open("系统设置", UI_SETTINGS);
    open("重启", UI_RESTART);
    open("取消", UI_SETTINGS);
    open("重启", UI_RESTART);
    open("确认", UI_OFF);
    assert(ui.power == UI_POWER_RESTART);
    UiPrefs prefs = ui.prefs;
    ui_init(&ui, &prefs, now, 2);
    wait_ms(1000);
    assert(ui.prefs.brightness == 90);
    open("系统设置", UI_SETTINGS);
    open("关机", UI_SHUTDOWN);
    open("确认", UI_OFF);
    assert(ui.power == UI_POWER_SLEEP && ui_backlight(&ui) == 0);
}

static void alarm_volume_and_preview(void)
{
    ui_init(&ui, NULL, now, 1);
    wait_ms(1000);
    ui.prefs.volume = 0;
    open("系统设置", UI_SETTINGS);
    open("闹钟", UI_ALARMS);
    open("闹钟音量", UI_ALARM_VOLUME);
    assert(ui_top_hold_available(&ui) && !ui_quick_volume_available(&ui));
    assert(ui.level == 50 && ui_alarm_audio_level(&ui) == 0);
    key(UI_PREVIOUS);
    key(UI_CONFIRM_HOLD);
    assert(ui_alarm_audio_level(&ui) == 40 && ui_volume(&ui) == 0);
    key(UI_NEXT);
    key(UI_NEXT);
    assert(ui_alarm_audio_level(&ui) == 60);
    wait_ms(3200);
    assert(ui_alarm_audio_level(&ui) == 0);
    key(UI_CONFIRM_HOLD);
    key(UI_CONFIRM_HOLD);
    assert(ui_alarm_audio_level(&ui) == 0);
    key(UI_CONFIRM_HOLD);
    const Alarm alarm = {7, 30, ALARM_DAILY, 1, "起床", 0};
    ui_alarm_ring(&ui, &alarm, 0);
    assert(ui_alarm_audio_level(&ui) == 50 && !ui.alarm_preview_until);
    key(UI_CONFIRM);
    assert(ui.screen == UI_ALARM_VOLUME && ui_alarm_audio_level(&ui) == 0);
    key(UI_CONFIRM_HOLD);
    key(UI_CONFIRM);
    assert(ui.screen == UI_ALARMS && ui.alarm_volume == 60 && ui_alarm_audio_level(&ui) == 0);
    label("闹钟音量");
    ui_alarm_ring(&ui, &alarm, 0);
    assert(ui_alarm_audio_level(&ui) == 60 && ui_volume(&ui) == 0);
    key(UI_CONFIRM);
}

static void playback_timers(void)
{
    ui_init(&ui, NULL, now, 1);
    wait_ms(1000);
    ui_set_signal(&ui, 3);
    open("收音机", UI_RADIO);
    find("定时停止");
    key(UI_CONFIRM);
    assert(ui.play_timer && !ui.play_until);
    find("经济之声");
    key(UI_CONFIRM);
    const uint64_t radio_until = now + 15 * 60000;
    assert(ui.play_until == radio_until);
    find("中国之声");
    key(UI_CONFIRM);
    ui_set_signal(&ui, 0);
    ui_set_signal(&ui, 3);
    assert(ui.play_until == radio_until);
    wait_ms(30000);
    assert(ui.screen == UI_STANDBY_CLOCK);
    assert(!strcmp(ui_standby_playback_title(&ui), "中国之声") && ui_play_remaining_minutes(&ui) == 15);
    ui.prefs.analog = 1;
    ui_reminder_next(&ui, (AlarmOccurrence){.at = sample_time + 600}, (AlarmOccurrence){.at = sample_time + 900});
    snapshot("standby-clock-playback");
    wait_ms((unsigned)(radio_until - now - 1));
    assert(ui.radio != RADIO_STOPPED && ui_play_remaining_minutes(&ui) == 1);
    wait_ms(1);
    assert(ui.screen == UI_STANDBY_CLOCK && ui.radio == RADIO_STOPPED && !ui.play_timer && !ui.play_until);
    assert(!ui_standby_playback_title(&ui));
    key(UI_CONFIRM);
    open("返回", UI_HOME);

    open("本地音乐", UI_LOCAL);
    ui.prefs.standby_photo = 1;
    const MusicCatalog catalog = {.state = MUSIC_READY, .count = 2, .ids = {15, 30},
                                  .titles = {"第一首", "第二首"}};
    ui_music_catalog(&ui, &catalog);
    key(UI_CONFIRM);
    find("定时停止");
    key(UI_CONFIRM);
    key(UI_CONFIRM);
    assert(ui.play_until == now + 30 * 60000);
    key(UI_CONFIRM);
    assert(ui.play_until == now + 60 * 60000);
    key(UI_CONFIRM);
    assert(!ui.play_until && !ui.play_timer && ui_music_playing(&ui));
    key(UI_CONFIRM);
    const uint64_t music_until = ui.play_until;
    ui_music_feedback(&ui, MUSIC_PLAYING);
    ui_music_feedback(&ui, MUSIC_FINISHED);
    assert(ui_music_playing(&ui) && ui.music_track == 1 && ui.play_until == music_until);
    wait_ms((unsigned)(music_until - now - 1));
    assert(ui.screen == UI_STANDBY_PHOTO && ui_music_playing(&ui));
    assert(!strcmp(ui_standby_playback_title(&ui), "第二首") && ui_play_remaining_minutes(&ui) == 1);
    snapshot("standby-photo-playback");
    wait_ms(1);
    assert(ui.screen == UI_STANDBY_PHOTO && !ui_music_playing(&ui) && !ui.play_timer && !ui.play_until);
    assert(!ui_standby_playback_title(&ui));
}

static void last_successful_radio_station(void)
{
    ui_init(&ui, NULL, now, 1);
    wait_ms(1000);
    ui_set_signal(&ui, 3);
    open("收音机", UI_RADIO);
    find("中国之声");
    key(UI_CONFIRM);
    const uint32_t epoch = ui.radio_epoch;
    ui_radio_feedback(&ui, epoch, RADIO_ONLINE);
    const uint32_t remembered = ui.radio_last_id;
    assert(remembered == ui_radio_station(&ui)->id && remembered != 0);
    find("音乐之声");
    key(UI_CONFIRM);
    ui_radio_feedback(&ui, epoch, RADIO_ONLINE);
    ui_radio_feedback(&ui, ui.radio_epoch, RADIO_FAILED);
    assert(ui.radio_last_id == remembered);

    ui_init(&ui, NULL, now, 1);
    ui.radio_station_id = ui.radio_last_id = remembered;
    const RadioCatalog reordered = {.count = 3, .stations = {
        radio_defaults.stations[2], radio_defaults.stations[0], radio_defaults.stations[1],
    }};
    ui_radio_catalog(&ui, &reordered);
    wait_ms(1000);
    open("收音机", UI_RADIO);
    label("中国之声");
    assert(ui.focus == 2 && ui.radio == RADIO_STOPPED);
    const RadioCatalog removed = {.count = 1, .stations = {radio_defaults.stations[0]}};
    ui_radio_catalog(&ui, &removed);
    label("经济之声");
    assert(ui.radio_last_id == 0 && ui.radio == RADIO_STOPPED);
}

int main(int argc, char **argv)
{
    if (argc == 2) frames = argv[1];
    ui_init(&ui, NULL, now, 1);
    assert(ui.screen == UI_SPLASH);
    snapshot("splash");
    wait_ms(999);
    assert(ui.screen == UI_SPLASH);
    wait_ms(1);
    assert(ui.screen == UI_HOME);
    snapshot("home");
    radio();
    radio_catalog_navigation();
    local_music();
    open("系统设置", UI_SETTINGS);
    display_settings();
    album_and_clock();
    uploaded_album();
    gallery_shortcut();
    alarm_ring();
    reminders_and_access();
    dialogue_and_power();
    alarm_volume_and_preview();
    playback_timers();
    last_successful_radio_station();
    puts("JC-02 UI flows passed.");
    return 0;
}
