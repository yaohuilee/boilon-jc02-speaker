#include "render.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint16_t code, offset; uint8_t width; } Glyph;
#include "assets/glyphs.inc"

#define RGB(r, g, b) ((uint16_t)((((r) & 248) << 8) | (((g) & 252) << 3) | ((b) >> 3)))
#define EDGE RGB(11, 30, 43)
#define GLOW RGB(36, 68, 84)
#define PANEL RGB(42, 71, 87)
#define OUTLINE RGB(100, 127, 141)
#define TEXT RGB(220, 232, 237)
#define MUTED RGB(181, 199, 208)
#define GOLD RGB(245, 220, 179)
#define CREAM RGB(255, 240, 216)
#define HONEY RGB(228, 188, 132)
#define INK RGB(48, 34, 23)
#define BRICK RGB(150, 61, 41)
#define CORAL RGB(255, 183, 166)
#define MINT RGB(165, 224, 201)

enum { BOX_X = 12, BOX_Y = 40, BOX = 216, FONT_HEIGHT = 18, PHOTO_SIZE = 180,
       GIF_FRAMES = 10, GIF_FRAME_MS = 210 };

static int smaller(int a, int b) { return a < b ? a : b; }
static int larger(int a, int b) { return a > b ? a : b; }

static uint16_t mix(uint16_t a, uint16_t b, unsigned opacity)
{
    unsigned r = ((a >> 11) * (16 - opacity) + (b >> 11) * opacity) / 16;
    unsigned g = (((a >> 5) & 63) * (16 - opacity) + ((b >> 5) & 63) * opacity) / 16;
    unsigned blue = ((a & 31) * (16 - opacity) + (b & 31) * opacity) / 16;
    return (uint16_t)((r << 11) | (g << 5) | blue);
}

static void pixel(uint16_t *frame, int x, int y, uint16_t color)
{
    if (x >= 0 && x < LCD_WIDTH && y >= 0 && y < LCD_HEIGHT) frame[y * LCD_WIDTH + x] = color;
}

static void rectangle(uint16_t *frame, int x, int y, int width, int height, uint16_t color)
{
    for (int row = larger(0, y); row < smaller(LCD_HEIGHT, y + height); ++row) {
        for (int col = larger(0, x); col < smaller(LCD_WIDTH, x + width); ++col) frame[row * LCD_WIDTH + col] = color;
    }
}

static void line(uint16_t *frame, int x, int y, int to_x, int to_y, uint16_t color)
{
    int dx = abs(to_x - x), dy = -abs(to_y - y);
    int step_x = x < to_x ? 1 : -1, step_y = y < to_y ? 1 : -1;
    int error = dx + dy;
    for (;;) {
        pixel(frame, x, y, color);
        if (x == to_x && y == to_y) break;
        const int twice_error = error * 2;
        if (twice_error >= dy) { error += dy; x += step_x; }
        if (twice_error <= dx) { error += dx; y += step_y; }
    }
}

static void rounded(uint16_t *frame, int x, int y, int w, int h, int radius,
                    uint16_t top, uint16_t bottom, uint16_t border)
{
    for (int row = 0; row < h; ++row) {
        int near_y = smaller(row, h - 1 - row);
        uint16_t fill = mix(top, bottom, (unsigned)(16 * row / h));
        for (int col = 0; col < w; ++col) {
            int near_x = smaller(col, w - 1 - col);
            int dx = larger(0, radius - near_x), dy = larger(0, radius - near_y);
            int distance = dx * dx + dy * dy;
            if (distance > radius * radius) continue;
            bool edge = near_x == 0 || near_y == 0 || distance > (radius - 1) * (radius - 1);
            pixel(frame, x + col, y + row, edge ? border : fill);
        }
    }
}

static void circle(uint16_t *frame, int x, int y, int radius, int thickness, uint16_t color)
{
    for (int dy = -radius; dy <= radius; ++dy) {
        for (int dx = -radius; dx <= radius; ++dx) {
            int distance = dx * dx + dy * dy;
            if (distance <= radius * radius && distance >= (radius - thickness) * (radius - thickness)) {
                pixel(frame, x + dx, y + dy, color);
            }
        }
    }
}

static unsigned next_code(const char **text)
{
    const unsigned char *p = (const unsigned char *)*text;
    unsigned code = *p++;
    if (code >= 0xc2 && code <= 0xef) {
        int follow = code < 0xe0 ? 1 : 2;
        code &= follow == 1 ? 31 : 15;
        while (follow-- && (*p & 0xc0) == 0x80) code = code * 64 + (*p++ & 63);
    } else if (code >= 0x80) {
        while ((*p & 0xc0) == 0x80) ++p;
        code = '?';
    }
    *text = (const char *)p;
    return code;
}

static const Glyph *find_glyph(unsigned code)
{
    size_t start = 0, end = sizeof(glyphs) / sizeof(glyphs[0]);
    while (start < end) {
        size_t middle = (start + end) / 2;
        if (glyphs[middle].code == code) return &glyphs[middle];
        if (glyphs[middle].code < code) start = middle + 1;
        else end = middle;
    }
    return find_glyph('?');
}

static int measure(const char *text, int scale)
{
    int width = 0;
    while (*text) width += find_glyph(next_code(&text))->width * scale;
    return width;
}

static void text_at(uint16_t *frame, const char *text, int x, int y, int scale, uint16_t color)
{
    while (*text) {
        const Glyph *glyph = find_glyph(next_code(&text));
        for (int row = 0; row < FONT_HEIGHT; ++row) {
            unsigned bits = glyph_rows[glyph->offset + row];
            for (int col = 0; col < glyph->width; ++col) {
                if (bits & (1u << col)) rectangle(frame, x + col * scale, y + row * scale, scale, scale, color);
            }
        }
        x += glyph->width * scale;
    }
}

static void center(uint16_t *frame, const char *text, int x, int y, int scale, uint16_t color)
{
    text_at(frame, text, x - measure(text, scale) / 2, y, scale, color);
}

static void icon(uint16_t *frame, UiIcon symbol, int x, int y, uint16_t color)
{
    y += 9;
    switch (symbol) {
    case ICON_RADIO:
        circle(frame, x, y, 8, 1, color);
        circle(frame, x, y, 4, 4, color);
        break;
    case ICON_MUSIC: case ICON_AUDIO:
        line(frame, x - 2, y + 5, x - 2, y - 7, color);
        line(frame, x - 1, y - 7, x + 6, y - 9, color);
        line(frame, x + 6, y - 9, x + 6, y + 2, color);
        circle(frame, x - 4, y + 6, 2, 2, color);
        circle(frame, x + 4, y + 3, 2, 2, color);
        break;
    case ICON_SETTINGS: case ICON_SUN:
        circle(frame, x, y, 5, symbol == ICON_SETTINGS ? 2 : 1, color);
        for (int i = 0; i < 8; ++i) {
            float angle = i * 0.785398163f;
            float sx = cosf(angle), sy = sinf(angle);
            line(frame, x + (int)(6 * sx), y + (int)(6 * sy), x + (int)(9 * sx), y + (int)(9 * sy), color);
        }
        break;
    case ICON_CLOCK:
        circle(frame, x, y + 1, 7, 1, color);
        line(frame, x, y - 3, x, y + 1, color);
        line(frame, x, y + 1, x + 3, y + 2, color);
        line(frame, x - 7, y - 6, x - 4, y - 9, color);
        line(frame, x + 7, y - 6, x + 4, y - 9, color);
        break;
    case ICON_AI:
        line(frame, x, y - 8, x, y + 8, color);
        line(frame, x - 8, y, x + 8, y, color);
        line(frame, x - 5, y - 5, x + 5, y + 5, color);
        line(frame, x - 5, y + 5, x + 5, y - 5, color);
        circle(frame, x, y, 3, 3, color);
        break;
    case ICON_PHOTO: case ICON_WEB:
        line(frame, x - 8, y - 6, x + 8, y - 6, color);
        line(frame, x - 8, y + 6, x + 8, y + 6, color);
        line(frame, x - 8, y - 6, x - 8, y + 6, color);
        line(frame, x + 8, y - 6, x + 8, y + 6, color);
        if (symbol == ICON_WEB) {
            line(frame, x - 8, y - 2, x + 8, y - 2, color);
            pixel(frame, x - 5, y - 4, color);
        } else {
            line(frame, x - 6, y + 5, x - 1, y - 1, color);
            line(frame, x - 1, y - 1, x + 3, y + 5, color);
            circle(frame, x + 4, y - 2, 2, 2, color);
        }
        break;
    case ICON_WIFI:
        for (int r = 3; r <= 9; r += 3) {
            for (int j = -r * 2 / 3; j <= r * 2 / 3; ++j) {
                pixel(frame, x + j, y + 6 - (int)sqrtf((float)(r * r - j * j)), color);
            }
        }
        circle(frame, x, y + 6, 1, 1, color);
        break;
    case ICON_BELL:
        line(frame, x - 7, y + 4, x + 7, y + 4, color);
        line(frame, x - 7, y + 4, x - 4, y, color);
        line(frame, x + 7, y + 4, x + 4, y, color);
        line(frame, x - 4, y, x - 4, y - 4, color);
        line(frame, x + 4, y, x + 4, y - 4, color);
        line(frame, x - 4, y - 4, x, y - 8, color);
        line(frame, x, y - 8, x + 4, y - 4, color);
        circle(frame, x, y + 7, 1, 1, color);
        break;
    case ICON_SPEECH:
        rounded(frame, x - 8, y - 6, 17, 11, 3, color, color, color);
        line(frame, x - 4, y + 4, x - 5, y + 8, color);
        for (int i = -4; i <= 4; i += 4) pixel(frame, x + i, y - 1, EDGE);
        break;
    case ICON_GRID:
        for (int row = -1; row <= 1; ++row) {
            for (int col = -1; col <= 1; ++col) rectangle(frame, x + 5 * col - 2, y + 5 * row - 2, 4, 4, color);
        }
        break;
    case ICON_POWER:
        for (int deg = 40; deg <= 320; deg += 4) {
            float angle = deg * 0.0174532925f;
            pixel(frame, x + (int)(7 * sinf(angle)), y - (int)(7 * cosf(angle)), color);
        }
        line(frame, x, y - 9, x, y - 1, color);
        break;
    case ICON_RESTART:
        circle(frame, x, y + 1, 7, 1, color);
        line(frame, x + 7, y + 1, x + 7, y - 7, color);
        line(frame, x + 7, y + 1, x + 2, y - 1, color);
        break;
    case ICON_BACK:
        line(frame, x - 7, y, x + 6, y, color);
        line(frame, x - 7, y, x - 2, y - 5, color);
        line(frame, x - 7, y, x - 2, y + 5, color);
        line(frame, x + 6, y, x + 6, y + 5, color);
        break;
    case ICON_NONE: break;
    }
}

static void wifi_icon(uint16_t *frame, unsigned signal, int x, int y)
{
    for (unsigned bar = 1; bar <= 3; ++bar) {
        int radius = 3 + 3 * bar;
        uint16_t color = bar <= signal ? TEXT : OUTLINE;
        for (int dx = -radius * 2 / 3; dx <= radius * 2 / 3; ++dx) {
            const int dy = (int)sqrtf((float)(radius * radius - dx * dx));
            pixel(frame, x + dx, y - dy, color);
            pixel(frame, x + dx, y - dy + 1, color);
        }
    }
    rectangle(frame, x - 1, y - 1, 3, 3, signal ? TEXT : OUTLINE);
    if (!signal) line(frame, x - 7, y - 12, x + 7, y + 1, CORAL);
}

static void volume_icon(uint16_t *frame, unsigned volume)
{
    rectangle(frame, 34, 272, 4, 6, TEXT);
    for (int x = 0; x < 5; ++x) rectangle(frame, 37 + x, 272 - x / 2, 1, 6 + x, TEXT);
    for (unsigned i = 1; i <= (volume * 3 + 99) / 100; ++i) {
        int x = 42 + i * 3;
        line(frame, x - 1, 275 - (int)i * 2, x, 274, TEXT);
        line(frame, x, 274, x, 276, TEXT);
        line(frame, x, 276, x - 1, 275 + (int)i * 2, TEXT);
    }
    if (!volume) {
        line(frame, 45, 272, 49, 277, MUTED);
        line(frame, 45, 277, 49, 272, MUTED);
    }
}

static void draw_frame(uint16_t *frame, const Ui *ui, const struct tm *clock, int battery)
{
    center(frame, ui_title(ui->screen), 120, 17, 1, TEXT);
    wifi_icon(frame, ui->signal, 45, 32);
    rounded(frame, 170, 19, 35, 14, 3, PANEL, PANEL, OUTLINE);
    rectangle(frame, 205, 23, 2, 6, TEXT);
    char value[12];
    if (battery >= 0) snprintf(value, sizeof(value), "%d%%", battery);
    else snprintf(value, sizeof(value), "--");
    center(frame, value, 187, 17, 1, TEXT);
    volume_icon(frame, ui_volume(ui));
    if (clock) snprintf(value, sizeof(value), "%02d:%02d", clock->tm_hour, clock->tm_min);
    else snprintf(value, sizeof(value), "--:--");
    center(frame, value, 120, 266, 1, TEXT);
}

static void choice(uint16_t *frame, UiChoice item, int x, int y, int w, int h, bool focused, bool danger)
{
    uint16_t border = focused ? (danger ? CORAL : GOLD) : OUTLINE;
    rounded(frame, x, y, w, h, smaller(11, h / 4), focused ? CREAM : PANEL,
            focused ? (danger ? CORAL : HONEY) : PANEL, border);
    uint16_t fg = focused ? INK : TEXT;
    if (item.icon != ICON_NONE && h >= 45) {
        icon(frame, item.icon, x + w / 2, y + h / 2 - 19, focused ? BRICK : MUTED);
        center(frame, item.label, x + w / 2, y + h / 2 + 1, 1, fg);
    } else if (item.value) {
        text_at(frame, item.label, x + 9, y + (h - FONT_HEIGHT) / 2, 1, fg);
        text_at(frame, item.value, x + w - measure(item.value, 1) - 9, y + (h - FONT_HEIGHT) / 2, 1,
                focused ? INK : GOLD);
    } else center(frame, item.label, x + w / 2, y + (h - FONT_HEIGHT) / 2, 1, fg);
}

static void carousel(uint16_t *frame, const Ui *ui, int height)
{
    const int count = ui_count(ui);
    const float progress = ui->carousel_step ? (float)(ui->now - ui->carousel_started) / UI_CAROUSEL_MS : 1.0f;
    const float movement = ui->carousel_step * (1.0f - progress) * (1.0f - progress);
    const int order[] = {-2, 2, -1, 1, 0};
    for (unsigned i = 0; i < sizeof(order) / sizeof(order[0]); ++i) {
        const int slot = order[i];
        const float offset = slot + movement;
        if (fabsf(offset) > 1.30f || (slot == -2 && ui->carousel_step <= 0) || (slot == 2 && ui->carousel_step >= 0)) continue;
        int index = ((int)ui->focus + slot + count) % count;
        char value[24];
        UiChoice item = ui_choice(ui, index, value, sizeof(value));
        float distance = fminf(1.15f, fabsf(offset));
        int w = (int)(100 - distance * 31), h = (int)(113 - distance * 34);
        int x = 120 + (int)(sinf(offset * 0.78f) * 116) - w / 2;
        choice(frame, item, x, BOX_Y + (height - h) / 2, w, h, slot == 0, false);
    }
}

static void menu(uint16_t *frame, const Ui *ui)
{
    if (ui->screen == UI_RADIO || ui->prefs.layout == UI_CAROUSEL) {
        carousel(frame, ui, ui->screen == UI_RADIO ? 161 : BOX);
        return;
    }
    int columns = ui->prefs.layout == UI_GRID4 ? 2 : 3;
    int per_page = columns * columns, page = ui->focus / per_page;
    int count = ui_count(ui), cell = (BOX - (columns - 1) * 6) / columns;
    for (int slot = 0; slot < per_page; ++slot) {
        int index = page * per_page + slot;
        int x = BOX_X + (slot % columns) * (cell + 6);
        int y = BOX_Y + (slot / columns) * (cell + 6);
        if (index < count) {
            char value[24];
            choice(frame, ui_choice(ui, index, value, sizeof(value)), x, y, cell, cell, index == (int)ui->focus, false);
        } else rounded(frame, x, y, cell, cell, 11, EDGE, EDGE, PANEL);
    }
    if (count > per_page) {
        char label[24];
        snprintf(label, sizeof(label), "%d/%d", page + 1, (count + per_page - 1) / per_page);
        center(frame, label, 191, 266, 1, MUTED);
    }
}

static void level_meter(uint16_t *frame, int y, unsigned level)
{
    rounded(frame, 42, y, 156, 10, 5, EDGE, EDGE, OUTLINE);
    rectangle(frame, 45, y + 3, 150 * (int)level / 100, 4, HONEY);
}

static void radio_summary(uint16_t *frame, const Ui *ui)
{
    static const char *const label[] = {"已停止", "正在连接", "直播中", "Wi-Fi 未连接", "缓冲中", "暂无法播放"};
    static const uint16_t color[] = {MUTED, GOLD, MINT, CORAL, GOLD, CORAL};
    char summary[64];
    if (ui->radio == RADIO_STOPPED) snprintf(summary, sizeof(summary), "%s", label[ui->radio]);
    else snprintf(summary, sizeof(summary), "%s · %s", ui_stations[ui->radio_station], label[ui->radio]);
    center(frame, summary, 120, 209, 1, color[ui->radio]);
    if (ui->radio_volume) {
        char value[12];
        snprintf(value, sizeof(value), "%u%%", ui_volume(ui));
        rounded(frame, 24, 62, 192, 137, 13, PANEL, EDGE, GOLD);
        center(frame, "音量", 120, 72, 1, CREAM);
        center(frame, value, 120, 96, 2, GOLD);
        level_meter(frame, 141, ui_volume(ui));
        center(frame, "中键减 · 下键加", 120, 165, 1, TEXT);
        center(frame, "上键确认返回", 120, 230, 1, GOLD);
        return;
    }
    const char *action = "上键播放";
    if (ui->focus == UI_STATION_COUNT) action = "上键返回";
    else if (ui->radio != RADIO_STOPPED) action = ui->focus == (unsigned)ui->radio_station ? "上键停止" : "上键切台";
    snprintf(summary, sizeof(summary), "%s · 长按音量", action);
    center(frame, summary, 120, 230, 1, GOLD);
}

static void options(uint16_t *frame, const Ui *ui)
{
    int top = BOX_Y + 38;
    if (ui->screen == UI_CHIME) {
        center(frame, "江汉关：整点奏乐后敲点", 120, 47, 1, GOLD);
        center(frame, "13:00 与夜间静默", 120, 67, 1, MUTED);
        top = 93;
    }
    if (ui->screen == UI_ALARMS || ui->screen == UI_PROMPTS) center(frame, "示例 · 设置服务待接入", 120, 54, 1, MUTED);
    unsigned count = ui_count(ui);
    const int height = smaller(41, (BOX_Y + BOX - top - 5 * ((int)count - 1)) / (int)count);
    for (unsigned i = 0; i < count; ++i) {
        char value[32];
        choice(frame, ui_choice(ui, i, value, sizeof(value)), BOX_X + 2, top + i * (height + 5),
               BOX - 4, height, ui->focus == i, false);
    }
}

static void qr(uint16_t *frame, const uint8_t *modules, int size, int x, int y)
{
    int scale = size <= 29 ? 3 : 2;
    rectangle(frame, x, y, (size + 8) * scale, (size + 8) * scale, 0xffff);
    for (int row = 0; row < size; ++row) {
        for (int col = 0; col < size; ++col) {
            if (modules[row * size + col]) rectangle(frame, x + (col + 4) * scale, y + (row + 4) * scale, scale, scale, 0);
        }
    }
}

static void access_page(uint16_t *frame, const Ui *ui, const UiDisplayData *data)
{
    if (ui->screen == UI_WIFI) {
        center(frame, data->hotspot ? "手机连接热点" : "配网服务待接入", 120, 51, 1, TEXT);
        if (data->hotspot) {
            center(frame, data->hotspot, 120, 71, 1, GOLD);
            char password[40];
            snprintf(password, sizeof(password), "密码 %s", data->hotspot_password);
            center(frame, password, 120, 90, 1, GOLD);
            if (data->qr_modules) qr(frame, data->qr_modules, data->qr_size, 27, 110);
            center(frame, "扫码配网", 178, 137, 1, GOLD);
            center(frame, "http://192.168.4.1", 120, 211, 1, GOLD);
        }
    } else {
        center(frame, data->web_url ? data->web_url : "Web 服务待接入", 120, 55, 1, GOLD);
        int center_x = 120;
        if (data->qr_modules) { qr(frame, data->qr_modules, data->qr_size, 18, 91); center_x = 174; }
        char code[16], timer[24];
        snprintf(code, sizeof(code), "%06u", ui->web_code);
        unsigned seconds = (unsigned)((ui->web_expires - ui->now + 999) / 1000);
        snprintf(timer, sizeof(timer), "剩余 %u 秒", seconds);
        center(frame, data->web_url ? "登录码" : "示例登录码", center_x, 105, 1, TEXT);
        center(frame, code, center_x, 128, 2, GOLD);
        center(frame, timer, center_x, 172, 1, MUTED);
    }
    center(frame, "上键返回", 120, 234, 1, GOLD);
}

static void clock_hand(uint16_t *frame, int cy, int size, float angle, uint16_t color)
{
    float radians = angle * 0.0174532925f;
    line(frame, 120, cy, 120 + (int)(size * sinf(radians)), cy - (int)(size * cosf(radians)), color);
}

static void clock_view(uint16_t *frame, const Ui *ui, const struct tm *clock)
{
    static const char *const weekdays[] = {"星期日", "星期一", "星期二", "星期三", "星期四", "星期五", "星期六"};
    char time_text[32] = "--:--", date_text[48] = "等待网络授时";
    if (clock) {
        const int hour = ui->prefs.hours12 ? (clock->tm_hour + 11) % 12 + 1 : clock->tm_hour;
        snprintf(time_text, sizeof(time_text), "%02d:%02d", hour, clock->tm_min);
        if (ui->prefs.seconds) snprintf(time_text + strlen(time_text), 4, ":%02d", clock->tm_sec);
        snprintf(date_text, sizeof(date_text), "%d年%d月%d日 %s", clock->tm_year + 1900,
                 clock->tm_mon + 1, clock->tm_mday, weekdays[clock->tm_wday]);
    }
    if (ui->prefs.alarms) icon(frame, ICON_CLOCK, 91, 15, GOLD);
    if (ui->prefs.chime) icon(frame, ICON_BELL, 120, 15, GOLD);
    if (ui->prefs.prompts) icon(frame, ICON_SPEECH, 149, 15, GOLD);
    int date_y = ui->prefs.analog ? 226 : 159;
    if (ui->prefs.analog) {
        const int cy = 128;
        circle(frame, 120, cy, 83, 2, OUTLINE);
        for (int tick = 0; tick < 12; ++tick) {
            float angle = tick * 0.523598776f;
            float sx = sinf(angle), sy = cosf(angle);
            line(frame, 120 + (int)(78 * sx), cy - (int)(78 * sy), 120 + (int)(72 * sx), cy - (int)(72 * sy), MUTED);
        }
        center(frame, "12", 120, 59, 1, CREAM); center(frame, "3", 181, 119, 1, CREAM);
        center(frame, "6", 120, 181, 1, CREAM); center(frame, "9", 59, 119, 1, CREAM);
        if (clock) {
            clock_hand(frame, cy, 41, (clock->tm_hour % 12) * 30 + clock->tm_min / 2.0f, CREAM);
            clock_hand(frame, cy, 57, clock->tm_min * 6 + clock->tm_sec / 10.0f, CREAM);
            if (ui->prefs.seconds) clock_hand(frame, cy, 65, clock->tm_sec * 6.0f, CORAL);
            circle(frame, 120, cy, 3, 3, CREAM);
        }
    } else {
        center(frame, time_text, 120, 108, 2, CREAM);
        if (clock && ui->prefs.hours12) center(frame, clock->tm_hour < 12 ? "AM" : "PM", 120, 140, 1, GOLD);
    }
    center(frame, date_text, 120, date_y, 1, MUTED);
    if (clock && ui->prefs.alarms) center(frame, clock->tm_hour * 60 + clock->tm_min >= 450 ? "闹钟 明天 07:30" : "闹钟 07:30", 120, date_y + 18, 1, GOLD);
    if (clock && ui->prefs.prompts) center(frame, clock->tm_hour >= 15 ? "提示 明天 15:00" : "提示 15:00", 120,
                                         date_y + (ui->prefs.alarms ? 36 : 18), 1, GOLD);
}

static void photo(uint16_t *frame, const Ui *ui, const UiDisplayData *data)
{
    const uint8_t *source = data->photos[ui->photo];
    if (!source) {
        center(frame, "相册为空", 120, 129, 1, MUTED);
        return;
    }
    if (ui->photo == 2) source += (ui->now / GIF_FRAME_MS % GIF_FRAMES) * PHOTO_SIZE * PHOTO_SIZE * 2;
    for (int y = 0; y < PHOTO_SIZE; ++y) {
        for (int x = 0; x < PHOTO_SIZE; ++x) {
            int index = (y * PHOTO_SIZE + x) * 2;
            frame[(y + 53) * LCD_WIDTH + x + 30] = source[index] | (uint16_t)(source[index + 1] << 8);
        }
    }
    if (ui->screen == UI_GALLERY) center(frame, ui->picking_photo ? "上键选定" : "上键返回", 120, 234, 1, GOLD);
}

static void content(uint16_t *frame, const Ui *ui, const UiDisplayData *data)
{
    switch (ui->screen) {
    case UI_LOCAL:
        center(frame, "本地音乐待接入", 120, 122, 1, GOLD);
        center(frame, "上键返回", 120, 231, 1, TEXT);
        break;
    case UI_AI: {
        const char *const words[] = {"待命", "聆听", "思考", "回复"};
        const char *const captions[] = {"", "我在听", "正在思考", "你好，我是小智。"};
        circle(frame, 120, 124, 32, 32, HONEY);
        circle(frame, 110, 121, 3, 3, INK);
        circle(frame, 130, 121, 3, 3, INK);
        if (ui->dialogue == AI_REPLY) line(frame, 114, 135, 126, 135, INK);
        center(frame, words[ui->dialogue], 120, 167, 1, GOLD);
        center(frame, captions[ui->dialogue], 120, 187, 1, TEXT);
        center(frame, "上键对话 · 下键返回", 120, 232, 1, MUTED);
        break;
    }
    case UI_WIFI: case UI_WEB: access_page(frame, ui, data); break;
    case UI_BRIGHTNESS: case UI_VOLUME: case UI_ALBUM_BRIGHTNESS: {
        int level = ui->level;
        char value[12];
        snprintf(value, sizeof(value), "%d%%", level);
        center(frame, value, 120, 102, 2, GOLD);
        level_meter(frame, 151, (unsigned)level);
        center(frame, "中键减 · 下键加", 120, 181, 1, TEXT);
        center(frame, "上键确认返回", 120, 229, 1, GOLD);
        break;
    }
    case UI_GALLERY: photo(frame, ui, data); break;
    case UI_REMINDER:
        center(frame, ui->reminder_source == UI_ALARMS ? "每天 07:30" : "每天 15:00", 120, 84, 1, GOLD);
        center(frame, ui_reminder_text(ui), 120, 126, 1, TEXT);
        center(frame, "示例 · 上键返回", 120, 231, 1, MUTED);
        break;
    case UI_RESTART: case UI_SHUTDOWN:
        center(frame, ui->screen == UI_SHUTDOWN ? "确认关机？" : "确认重启？", 120, 121, 1, CORAL);
        for (unsigned index = 0; index < 2; ++index) {
            choice(frame, ui_choice(ui, index, NULL, 0), 14 + index * 108, 207, 104, 45, ui->focus == index, index == 1);
        }
        break;
    default: options(frame, ui); break;
    }
}

void ui_render(uint16_t *frame, const Ui *ui, time_t utc, const UiDisplayData *data)
{
    struct tm storage;
    struct tm *clock = NULL;
    if (utc >= 1700000000) {
        utc += 8 * 3600;
#ifdef _WIN32
        if (gmtime_s(&storage, &utc) == 0) clock = &storage;
#else
        clock = gmtime_r(&utc, &storage);
#endif
    }
    bool clock_screen = ui->screen == UI_CLOCK || ui->screen == UI_STANDBY_CLOCK;
    for (int y = 0; y < LCD_HEIGHT; ++y) {
        unsigned light = (unsigned)larger(0, 16 - abs(y - 103) / 10);
        rectangle(frame, 0, y, LCD_WIDTH, 1, ui->screen == UI_OFF || ui->screen == UI_STANDBY_PHOTO
                   ? 0 : clock_screen ? EDGE : mix(EDGE, GLOW, light));
    }
    if (ui->screen == UI_OFF) return;
    if (ui->screen == UI_SPLASH) {
        center(frame, "boilon", 120, 107, 3, CREAM);
        center(frame, "JC-02", 120, 169, 1, MUTED);
    } else if (clock_screen) clock_view(frame, ui, clock);
    else if (ui->screen == UI_STANDBY_PHOTO) photo(frame, ui, data);
    else {
        draw_frame(frame, ui, clock, data->battery);
        if (ui_is_menu(ui->screen)) {
            menu(frame, ui);
            if (ui->screen == UI_RADIO) radio_summary(frame, ui);
        } else content(frame, ui, data);
    }
}
