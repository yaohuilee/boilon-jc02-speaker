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
    assert(ui.radio_volume && ui_volume(&ui) == saved_volume);
    key(UI_PREVIOUS);
    assert(ui_volume(&ui) == saved_volume - 10 && ui.prefs.volume == saved_volume);
    assert(ui.radio_station == STATION_ECONOMY && ui.focus == STATION_CHINA &&
           ui.radio == RADIO_ONLINE && ui.radio_epoch == epoch && ui.prefs_revision == saved_revision);
    snapshot("radio-volume");
    key(UI_CONFIRM);
    assert(!ui.radio_volume && ui.prefs.volume == saved_volume - 10 &&
           ui.prefs_revision == saved_revision + 1 && ui.radio_epoch == epoch);
    key(UI_CONFIRM);
    assert(ui.radio_station == STATION_CHINA && ui.radio == RADIO_CONNECTING && ui.radio_epoch != epoch);
    ui_radio_feedback(&ui, epoch, RADIO_ONLINE);
    assert(ui.radio == RADIO_CONNECTING);
    epoch = ui.radio_epoch;
    ui_radio_feedback(&ui, epoch, RADIO_ONLINE);
    wait_ms(30000);
    assert(ui.screen == UI_STANDBY_CLOCK && ui_radio_volume_available(&ui));
    key(UI_CONFIRM_HOLD);
    assert(ui.screen == UI_RADIO && ui.radio_volume && ui.focus == STATION_CHINA && ui.radio_epoch == epoch);
    key(UI_NEXT);
    wait_ms(30000);
    assert(ui.screen == UI_STANDBY_CLOCK && ui_volume(&ui) == saved_volume);
    key(UI_CONFIRM);
    assert(ui.screen == UI_RADIO && ui.radio_volume);
    key(UI_CONFIRM);
    assert(!ui.radio_volume && ui.prefs.volume == saved_volume && ui.radio_epoch == epoch);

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

static void reminders_and_access(void)
{
    open("闹钟", UI_ALARMS);
    key(UI_CONFIRM);
    assert(ui.prefs.alarms);
    open("起床闹钟", UI_REMINDER);
    assert(!strcmp(ui_reminder_text(&ui), "起床闹钟"));
    key(UI_CONFIRM);
    open("返回", UI_SETTINGS);
    open("语音提示", UI_PROMPTS);
    key(UI_CONFIRM);
    open("喝水提示", UI_REMINDER);
    assert(ui.prefs.prompts && !strcmp(ui_reminder_text(&ui), "喝杯水，休息一会儿。"));
    key(UI_CONFIRM);
    open("返回", UI_SETTINGS);

    open("整点报时", UI_CHIME);
    key(UI_CONFIRM);
    assert(ui.prefs.chime == 1);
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

static void dialogue_and_power(void)
{
    open("小智 AI", UI_AI);
    key(UI_CONFIRM);
    assert(ui.dialogue == AI_LISTEN);
    wait_ms(2400);
    assert(ui.dialogue == AI_THINK);
    wait_ms(1500);
    assert(ui.dialogue == AI_REPLY);
    snapshot("dialogue");
    key(UI_CONFIRM);
    assert(ui.dialogue == AI_IDLE);
    key(UI_NEXT);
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
    open("系统设置", UI_SETTINGS);
    display_settings();
    album_and_clock();
    reminders_and_access();
    dialogue_and_power();
    puts("JC-02 UI flows passed.");
    return 0;
}
