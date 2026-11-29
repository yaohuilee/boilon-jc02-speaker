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
#define AI_BACKGROUND RGB(20, 44, 57)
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

enum { BOX_X = 12, BOX_Y = 40, BOX = 216, FONT_HEIGHT = 18, PHOTO_SIZE = ALBUM_SIDE,
       GIF_FRAMES = 10, GIF_FRAME_MS = 210 };
enum { FOOTER_TEXT_Y = 272, FOOTER_INSET = 40 };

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

static const uint8_t *caption_glyph(const uint8_t *font, unsigned code)
{
    if (!font) return NULL;
    size_t index;
    if (code >= 0x4e00 && code < 0xa000) index = code - 0x4e00;
    else if (code >= 0x3000 && code < 0x3040) index = 0x5200 + code - 0x3000;
    else if (code >= 0xff00 && code < 0xfff0) index = 0x5240 + code - 0xff00;
    else return NULL;
    return font + index * FONT_HEIGHT * 2;
}

static int caption_width(const uint8_t *font, const char *text)
{
    int width = 0;
    while (*text) {
        const unsigned code = next_code(&text);
        width += caption_glyph(font, code) ? 15 : find_glyph(code)->width;
    }
    return width;
}

static const char *font_line(uint16_t *frame, const uint8_t *font, const char *text,
                             int x, int right, int y, uint16_t color)
{
    while (*text == ' ') ++text;
    while (*text) {
        const char *following = text;
        const unsigned code = next_code(&following);
        const uint8_t *cjk = caption_glyph(font, code);
        const Glyph *fallback = cjk ? NULL : find_glyph(code);
        const int width = cjk ? 15 : fallback->width;
        if (x + width > right) break;
        if (frame) {
            for (int row = 0; row < FONT_HEIGHT; ++row) {
                const unsigned bits = cjk ? cjk[row * 2] | (unsigned)cjk[row * 2 + 1] << 8
                                          : glyph_rows[fallback->offset + row];
                for (int col = 0; col < width; ++col) {
                    if (bits & (1u << col)) pixel(frame, x + col, y + row, color);
                }
            }
        }
        x += width;
        text = following;
    }
    while (*text == ' ') ++text;
    return text;
}

static const char *caption_centered_line(uint16_t *frame, const uint8_t *font, const char *text,
                                         int x, int width, int y, uint16_t color, bool last_line)
{
    while (*text == ' ') ++text;
    const char *next = font_line(NULL, font, text, 0, width, 0, color);
    const bool truncate = last_line && *next;
    if (truncate) next = font_line(NULL, font, text, 0, width - caption_width(font, "..."), 0, color);
    const char *end = next;
    while (end > text && end[-1] == ' ') --end;
    char line[MUSIC_TITLE_BYTES + 4];
    snprintf(line, sizeof(line), "%.*s%s", (int)(end - text), text, truncate ? "..." : "");
    const int left = x + (width - caption_width(font, line)) / 2;
    font_line(frame, font, line, left, x + width, y, color);
    return next;
}

static const char *caption_line(uint16_t *frame, const uint8_t *font, const char *text, int y)
{
    return font_line(frame, font, text, 56, 224, y, TEXT);
}

static int caption(uint16_t *frame, const uint8_t *font, const char *speaker, const char *text,
                   int y, uint16_t color, uint64_t page)
{
    if (!*text) return 0;
    while (page--) {
        const char *next = caption_line(NULL, font, caption_line(NULL, font, text, 0), 0);
        if (!*next) break;
        text = next;
    }
    text_at(frame, speaker, 16, y, 1, color);
    const char *next = caption_line(frame, font, text, y);
    if (!*next) return 19;
    caption_line(frame, font, next, y + 19);
    return 38;
}

static void icon(uint16_t *frame, UiIcon symbol, int x, int y, int size, uint16_t color)
{
#define ICON_X(offset) (x + (offset) * size / 18)
#define ICON_Y(offset) (y + (offset) * size / 18)
#define ICON_SIZE(length) (((length) * size + 9) / 18)
#define ICON_LINE(x1, y1, x2, y2) line(frame, ICON_X(x1), ICON_Y(y1), ICON_X(x2), ICON_Y(y2), color)
#define ICON_CIRCLE(dx, dy, radius, stroke) circle(frame, ICON_X(dx), ICON_Y(dy), ICON_SIZE(radius), ICON_SIZE(stroke), color)
    switch (symbol) {
    case ICON_RADIO:
        ICON_CIRCLE(0, 0, 8, 1);
        ICON_CIRCLE(0, 0, 4, 4);
        break;
    case ICON_MUSIC: case ICON_AUDIO:
        ICON_LINE(-2, 5, -2, -7);
        ICON_LINE(-1, -7, 6, -9);
        ICON_LINE(6, -9, 6, 2);
        ICON_CIRCLE(-4, 6, 2, 2);
        ICON_CIRCLE(4, 3, 2, 2);
        break;
    case ICON_SETTINGS: case ICON_SUN:
        ICON_CIRCLE(0, 0, 5, symbol == ICON_SETTINGS ? 2 : 1);
        for (int i = 0; i < 8; ++i) {
            float angle = i * 0.785398163f;
            float sx = cosf(angle), sy = sinf(angle);
            line(frame, x + (int)(ICON_SIZE(6) * sx), y + (int)(ICON_SIZE(6) * sy),
                 x + (int)(ICON_SIZE(9) * sx), y + (int)(ICON_SIZE(9) * sy), color);
        }
        break;
    case ICON_CLOCK:
        ICON_CIRCLE(0, 1, 7, 1);
        ICON_LINE(0, -3, 0, 1);
        ICON_LINE(0, 1, 3, 2);
        ICON_LINE(-7, -6, -4, -9);
        ICON_LINE(7, -6, 4, -9);
        break;
    case ICON_AI:
        ICON_LINE(0, -8, 0, 8);
        ICON_LINE(-8, 0, 8, 0);
        ICON_LINE(-5, -5, 5, 5);
        ICON_LINE(-5, 5, 5, -5);
        ICON_CIRCLE(0, 0, 3, 3);
        break;
    case ICON_PHOTO: case ICON_WEB:
        ICON_LINE(-8, -6, 8, -6);
        ICON_LINE(-8, 6, 8, 6);
        ICON_LINE(-8, -6, -8, 6);
        ICON_LINE(8, -6, 8, 6);
        if (symbol == ICON_WEB) {
            ICON_LINE(-8, -2, 8, -2);
            pixel(frame, ICON_X(-5), ICON_Y(-4), color);
        } else {
            ICON_LINE(-6, 5, -1, -1);
            ICON_LINE(-1, -1, 3, 5);
            ICON_CIRCLE(4, -2, 2, 2);
        }
        break;
    case ICON_WIFI:
        for (int r = 3; r <= 9; r += 3) {
            const int radius = ICON_SIZE(r);
            for (int j = -radius * 2 / 3; j <= radius * 2 / 3; ++j) {
                pixel(frame, x + j, ICON_Y(6) - (int)sqrtf((float)(radius * radius - j * j)), color);
            }
        }
        ICON_CIRCLE(0, 6, 1, 1);
        break;
    case ICON_BELL:
        ICON_LINE(-7, 4, 7, 4);
        ICON_LINE(-7, 4, -4, 0);
        ICON_LINE(7, 4, 4, 0);
        ICON_LINE(-4, 0, -4, -4);
        ICON_LINE(4, 0, 4, -4);
        ICON_LINE(-4, -4, 0, -8);
        ICON_LINE(0, -8, 4, -4);
        ICON_CIRCLE(0, 7, 1, 1);
        break;
    case ICON_SPEECH:
        rounded(frame, ICON_X(-8), ICON_Y(-6), ICON_SIZE(17), ICON_SIZE(11), ICON_SIZE(3), color, color, color);
        ICON_LINE(-4, 4, -5, 8);
        for (int i = -4; i <= 4; i += 4) pixel(frame, ICON_X(i), ICON_Y(-1), EDGE);
        break;
    case ICON_GRID:
        for (int row = -1; row <= 1; ++row) {
            for (int col = -1; col <= 1; ++col) {
                rectangle(frame, ICON_X(5 * col - 2), ICON_Y(5 * row - 2), ICON_SIZE(4), ICON_SIZE(4), color);
            }
        }
        break;
    case ICON_POWER:
        for (int deg = 40; deg <= 320; deg += 4) {
            float angle = deg * 0.0174532925f;
            pixel(frame, x + (int)(ICON_SIZE(7) * sinf(angle)), y - (int)(ICON_SIZE(7) * cosf(angle)), color);
        }
        ICON_LINE(0, -9, 0, -1);
        break;
    case ICON_RESTART:
        ICON_CIRCLE(0, 1, 7, 1);
        ICON_LINE(7, 1, 7, -7);
        ICON_LINE(7, 1, 2, -1);
        break;
    case ICON_BACK:
        ICON_LINE(-7, 0, 6, 0);
        ICON_LINE(-7, 0, -2, -5);
        ICON_LINE(-7, 0, -2, 5);
        ICON_LINE(6, 0, 6, 5);
        break;
    case ICON_NONE: break;
    }
#undef ICON_CIRCLE
#undef ICON_LINE
#undef ICON_SIZE
#undef ICON_Y
#undef ICON_X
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
    const int left = FOOTER_INSET, y = FOOTER_TEXT_Y + 6;
    rectangle(frame, left, y, 4, 6, TEXT);
    for (int offset = 0; offset < 5; ++offset) {
        rectangle(frame, left + 3 + offset, y - offset / 2, 1, 6 + offset, TEXT);
    }
    for (unsigned i = 1; i <= (volume * 3 + 99) / 100; ++i) {
        int x = left + 8 + (int)i * 3;
        line(frame, x - 1, y + 3 - (int)i * 2, x, y + 2, TEXT);
        line(frame, x, y + 2, x, y + 4, TEXT);
        line(frame, x, y + 4, x - 1, y + 3 + (int)i * 2, TEXT);
    }
    if (!volume) {
        line(frame, left + 11, y, left + 15, y + 5, MUTED);
        line(frame, left + 11, y + 5, left + 15, y, MUTED);
    }
}

static void battery_icon(uint16_t *frame, int battery)
{
    enum { X = 168, Y = 16, WIDTH = 38, HEIGHT = 20, INSET = 3, FULL_PERCENT = 95 };
    const uint16_t fill = RGB(43, 101, 95);
    rounded(frame, X, Y, WIDTH, HEIGHT, 4, EDGE, EDGE, OUTLINE);
    rectangle(frame, X + WIDTH, Y + 7, 2, 6, TEXT);

    char value[8] = "--";
    if (battery >= 0) {
        const int percent = smaller(100, battery);
        const int inner_width = WIDTH - 2 * INSET;
        const int filled = percent >= FULL_PERCENT ? inner_width : (percent * inner_width + 50) / 100;
        if (filled > 0) {
            rounded(frame, X + INSET, Y + INSET, filled, HEIGHT - 2 * INSET,
                    smaller(2, filled / 2), fill, fill, fill);
        }
        snprintf(value, sizeof(value), "%d", percent);
    }
    center(frame, value, X + WIDTH / 2, Y + 2, 1, TEXT);
}

static void draw_frame(uint16_t *frame, const Ui *ui, const struct tm *clock, int battery)
{
    center(frame, ui_title(ui->screen), 120, 17, 1, TEXT);
    wifi_icon(frame, ui->signal, 45, 32);
    battery_icon(frame, battery);
    char value[12];
    volume_icon(frame, ui_volume(ui));
    if (clock) snprintf(value, sizeof(value), "%02d:%02d", clock->tm_hour, clock->tm_min);
    else snprintf(value, sizeof(value), "--:--");
    center(frame, value, LCD_WIDTH / 2, FOOTER_TEXT_Y, 1, TEXT);
}

static void choice(uint16_t *frame, UiChoice item, int x, int y, int w, int h, bool focused, bool danger)
{
    uint16_t border = focused ? (danger ? CORAL : GOLD) : OUTLINE;
    rounded(frame, x, y, w, h, smaller(11, h / 4), focused ? CREAM : PANEL,
            focused ? (danger ? CORAL : HONEY) : PANEL, border);
    uint16_t fg = focused ? INK : TEXT;
    if (item.icon != ICON_NONE && h >= 45) {
        const int icon_size = smaller(34, 22 + (h - 45) / 5);
        const int icon_y = y + larger(13, h / 2 - 11);
        const int label_y = y + h / 2 + smaller(10, larger(4, icon_size - 18));
        icon(frame, item.icon, x + w / 2, icon_y, icon_size, focused ? BRICK : MUTED);
        center(frame, item.label, x + w / 2, label_y, 1, fg);
    } else if (item.value) {
        text_at(frame, item.label, x + 9, y + (h - FONT_HEIGHT) / 2, 1, fg);
        text_at(frame, item.value, x + w - measure(item.value, 1) - 9, y + (h - FONT_HEIGHT) / 2, 1,
                focused ? INK : GOLD);
    } else center(frame, item.label, x + w / 2, y + (h - FONT_HEIGHT) / 2, 1, fg);
}

static void carousel(uint16_t *frame, const Ui *ui, int height, const uint8_t *font)
{
    const int count = ui_count(ui);
    const float progress = ui->carousel_step ? (float)(ui->now - ui->carousel_started) / UI_CAROUSEL_MS : 1.0f;
    const float movement = ui->carousel_step * (1.0f - progress) * (1.0f - progress);
    const int order[] = {-2, 2, -1, 1, 0};
    for (unsigned i = 0; i < sizeof(order) / sizeof(order[0]); ++i) {
        const int slot = order[i];
        const float offset = slot + movement;
        if (fabsf(offset) > 1.30f || (slot == -2 && ui->carousel_step <= 0) || (slot == 2 && ui->carousel_step >= 0)) continue;
        int index = ((int)ui->focus + slot + 2 * count) % count;
        if (count == 1 && slot) continue;
        char value[24];
        UiChoice item = ui_choice(ui, index, value, sizeof(value));
        float distance = fminf(1.15f, fabsf(offset));
        int w = (int)(100 - distance * 31), h = (int)(113 - distance * 34);
        int x = 120 + (int)(sinf(offset * 0.78f) * 116) - w / 2;
        const int y = BOX_Y + (height - h) / 2;
        if (ui->screen == UI_LOCAL || ui->screen == UI_RADIO) {
            const char *title = item.label;
            item.label = "";
            choice(frame, item, x, y, w, h, slot == 0, false);
            const uint16_t color = slot == 0 ? INK : TEXT;
            const int top = y + (item.icon != ICON_NONE ? h / 2 + 8 : (h - FONT_HEIGHT) / 2);
            const bool two_lines = item.icon != ICON_NONE && top + 2 * FONT_HEIGHT + 1 <= y + h - 4;
            const char *rest = caption_centered_line(frame, font, title, x + 4, w - 8, top, color, !two_lines);
            if (two_lines && *rest) {
                caption_centered_line(frame, font, rest, x + 4, w - 8, top + FONT_HEIGHT + 1, color, true);
            }
        } else choice(frame, item, x, y, w, h, slot == 0, false);
    }
}

static void menu(uint16_t *frame, const Ui *ui, const uint8_t *font)
{
    if (ui->screen == UI_RADIO || ui->screen == UI_LOCAL || ui->prefs.layout == UI_CAROUSEL) {
        carousel(frame, ui, ui->screen == UI_RADIO || ui->screen == UI_LOCAL ? 161 : BOX, font);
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
        center(frame, label, LCD_WIDTH - FOOTER_INSET - 14, FOOTER_TEXT_Y, 1, MUTED);
    }
}

static void level_meter(uint16_t *frame, int y, unsigned level)
{
    rounded(frame, 42, y, 156, 10, 5, EDGE, EDGE, OUTLINE);
    rectangle(frame, 45, y + 3, 150 * (int)level / 100, 4, HONEY);
}

static void volume_overlay(uint16_t *frame, const Ui *ui)
{
    const unsigned volume = ui_volume(ui);
    char value[12];
    snprintf(value, sizeof(value), "%u%%", volume);
    rounded(frame, 24, 62, 192, 137, 13, PANEL, EDGE, GOLD);
    center(frame, "音量", 120, 72, 1, CREAM);
    center(frame, value, 120, 96, 2, GOLD);
    level_meter(frame, 141, volume);
    center(frame, "中键减 · 下键加", 120, 165, 1, TEXT);
    center(frame, "上键确认返回", 120, 230, 1, GOLD);
}

static void radio_summary(uint16_t *frame, const Ui *ui, const uint8_t *font)
{
    static const char *const label[] = {"已停止", "正在连接", "直播中", "Wi-Fi 未连接", "缓冲中", "暂无法播放"};
    static const uint16_t color[] = {MUTED, GOLD, MINT, CORAL, GOLD, CORAL};
    char summary[64];
    if (ui->volume_overlay) {
        volume_overlay(frame, ui);
        return;
    }
    if (ui_is_play_timer(ui, ui->focus)) {
        const char *timer = ui_play_timer_label(ui, summary, sizeof(summary));
        caption_centered_line(frame, font, timer, 20, 200, 209, GOLD, true);
        caption_centered_line(frame, font, "上键切换 · 长按音量", 20, 200, 230, GOLD, true);
        return;
    }
    const RadioStation *station = ui_radio_station(ui);
    if (!station) font_line(frame, font, "在 Web 配置添加电台", 38, 220, 209, MUTED);
    else if (ui->radio == RADIO_STOPPED) center(frame, label[ui->radio], 120, 209, 1, MUTED);
    else {
        const int status_x = 220 - caption_width(font, label[ui->radio]);
        font_line(frame, font, station->name, 20, status_x - 9, 209, color[ui->radio]);
        font_line(frame, font, label[ui->radio], status_x, 220, 209, color[ui->radio]);
    }
    const char *action = "上键播放";
    if (ui->focus == ui_count(ui) - 1) action = "上键返回";
    else if (ui->radio != RADIO_STOPPED) action = ui->focus == (unsigned)ui->radio_station ? "上键停止" : "上键切台";
    snprintf(summary, sizeof(summary), "%s · 长按音量", action);
    caption_centered_line(frame, font, summary, 20, 200, 230, GOLD, true);
}

static void music_summary(uint16_t *frame, const Ui *ui, const uint8_t *font)
{
    if (ui->volume_overlay) {
        volume_overlay(frame, ui);
        return;
    }
    const MusicCatalog *catalog = ui->music_catalog;
    const char *status = "正在扫描 microSD";
    const char *action = "上键返回";
    char timer[32];
    if (catalog) {
        if (catalog->state == MUSIC_CARD_ERROR) status = "无法读取 microSD";
        else if (!catalog->count) status = "未找到 MP3";
        else {
            static const char *const labels[] = {"已停止", "正在打开", "播放中", "暂无法播放"};
            status = labels[ui->music];
        }
        if (ui->focus < catalog->count) {
            action = !ui_music_playing(ui) ? "上键播放" :
                     ui->music_track == ui->focus ? "上键停止" : "上键切曲";
            char count[18];
            snprintf(count, sizeof(count), "%u / %u", ui->focus + 1, catalog->count);
            center(frame, count, 181, 207, 1, MUTED);
        } else if (ui->focus == catalog->count) action = "上键重新扫描";
        else if (ui_is_play_timer(ui, ui->focus)) {
            status = ui_play_timer_label(ui, timer, sizeof(timer));
            action = "上键切换";
        } else if (ui->focus < ui_count(ui) - 1) {
            status = ui_music_mode_label(ui);
            action = "上键切换";
        }
    }
    font_line(frame, font, status, 25, 218, 207, ui->music == MUSIC_PLAYING ? MINT : GOLD);
    char help[48];
    snprintf(help, sizeof(help), "%s · 长按音量", action);
    font_line(frame, font, help, 27, 224, 230, TEXT);
}

static void options(uint16_t *frame, const Ui *ui, const uint8_t *font)
{
    int top = BOX_Y + 38;
    if (ui->screen == UI_CHIME) {
        center(frame, "江汉关：整点奏乐后敲点", 120, 47, 1, GOLD);
        center(frame, "08:00-12:00 / 14:00-21:00", 120, 67, 1, MUTED);
        top = 93;
    }
    unsigned count = ui_count(ui);
    const int height = smaller(41, (BOX_Y + BOX - top - 5 * ((int)count - 1)) / (int)count);
    for (unsigned i = 0; i < count; ++i) {
        char value[32];
        UiChoice item = ui_choice(ui, i, value, sizeof(value));
        const int y = top + i * (height + 5);
        const bool focused = ui->focus == i;
        const bool fixed_image = ui->screen == UI_ALBUM_SETTINGS && i == 1 && !ui->prefs.album_rotate;
        const char *name = item.value;
        if (fixed_image) item.value = "";
        choice(frame, item, BOX_X + 2, y, BOX - 4, height, focused, false);
        if (fixed_image) font_line(frame, font, name, 104, 216, y + (height - FONT_HEIGHT) / 2, focused ? INK : GOLD);
    }
}

static void reminder_options(uint16_t *frame, const Ui *ui, const uint8_t *font)
{
    enum { PAGE_ROWS = 4 };
    const unsigned count = ui_count(ui), start = ui->focus / PAGE_ROWS * PAGE_ROWS;
    if (ui_reminder_slot(ui, ui->screen, 1) < 0) {
        font_line(frame, font, "在 Web 配置添加", 19, 221, 55, MUTED);
    } else if (count > PAGE_ROWS) {
        char page[28];
        snprintf(page, sizeof(page), "%u / %u", start / PAGE_ROWS + 1, (count + PAGE_ROWS - 1) / PAGE_ROWS);
        center(frame, page, 120, 52, 1, MUTED);
    }
    for (unsigned i = start; i < count && i < start + PAGE_ROWS; ++i) {
        char value[32];
        UiChoice entry = ui_choice(ui, i, value, sizeof(value));
        const int y = 78 + (i - start) * 44;
        const bool focused = i == ui->focus;
        if (ui_reminder_slot(ui, ui->screen, i) < 0) {
            choice(frame, entry, 14, y, 212, 39, focused, false);
        } else {
            const char *name = entry.label;
            entry.label = "";
            choice(frame, entry, 14, y, 212, 39, focused, false);
            font_line(frame, font, name, 23, 212 - measure(entry.value, 1), y + 10, focused ? INK : TEXT);
        }
    }
}

static void alarm_info(uint16_t *frame, const Alarm *alarm, const uint8_t *font, bool ringing)
{
    char time_text[8];
    snprintf(time_text, sizeof(time_text), "%02u:%02u", (unsigned)alarm->hour, (unsigned)alarm->minute);
    if (ringing) {
        icon(frame, ICON_CLOCK, 120, 76, 42, GOLD);
        center(frame, "闹钟", 120, 104, 1, CREAM);
    }
    center(frame, time_text, 120, ringing ? 131 : 66, 2, GOLD);
    const int y = ringing ? 189 : 110;
    const char *rest = font_line(frame, font, alarm->name, 22, 220, y, TEXT);
    font_line(frame, font, rest, 22, 220, y + 21, TEXT);
    if (!ringing) {
        static const char *const days[] = {"一", "二", "三", "四", "五", "六", "日"};
        if (alarm->date) {
            char date[11];
            alarm_date_format(alarm->date, date);
            center(frame, date, 120, 166, 1, GOLD);
        } else if (alarm->days == ALARM_DAILY) center(frame, "每天", 120, 166, 1, GOLD);
        else {
            for (unsigned i = 0; i < 7; ++i) {
                center(frame, days[i], 43 + i * 26, 166, 1, alarm->days & (1u << i) ? GOLD : MUTED);
            }
        }
        center(frame, alarm->enabled ? "开启" : "关闭", 120, 184, 1, TEXT);
    } else {
        font_line(frame, font, "上键停止", 75, 220, 235, MUTED);
        font_line(frame, font, "下键 5 分钟后再响", 47, 220, 256, MUTED);
    }
}

static void prompt_info(uint16_t *frame, const Prompt *prompt, const uint8_t *font)
{
    char times[32];
    if (prompt->interval) {
        snprintf(times, sizeof(times), "%02u:%02u-%02u:%02u / %u min",
                 (unsigned)prompt->start / 60, (unsigned)prompt->start % 60,
                 (unsigned)prompt->end / 60, (unsigned)prompt->end % 60, (unsigned)prompt->interval);
    } else snprintf(times, sizeof(times), "%02u:%02u", (unsigned)prompt->start / 60, (unsigned)prompt->start % 60);
    text_at(frame, times, 15, 53, 1, GOLD);
    center(frame, prompt->enabled ? "开启" : "关闭", 201, 53, 1, TEXT);
    static const char *const days[] = {"一", "二", "三", "四", "五", "六", "日"};
    for (unsigned i = 0; i < 7; ++i) {
        center(frame, days[i], 43 + i * 26, 76, 1, prompt->days & (1u << i) ? GOLD : MUTED);
    }
    const char *text = prompt->text;
    for (int y = 101; *text && y <= 200; y += 19) {
        text = font_line(frame, font, text, 14, 226, y, TEXT);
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

static void clock_digit(uint16_t *frame, char digit, int x, int y)
{
    static const unsigned segments[] = {0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f};
    static const struct { int x, y, w, h; } bars[] = {
        {7, 0, 29, 8}, {35, 8, 8, 27}, {35, 40, 8, 27}, {7, 67, 29, 8},
        {0, 40, 8, 27}, {0, 8, 8, 27}, {7, 33, 29, 8},
    };
    const unsigned mask = digit == '-' ? 0x40 : segments[digit - '0'];
    for (unsigned i = 0; i < sizeof(bars) / sizeof(bars[0]); ++i) {
        if (mask & (1u << i)) {
            rounded(frame, x + bars[i].x, y + bars[i].y, bars[i].w, bars[i].h, 4, CREAM, CREAM, CREAM);
        }
    }
}

static void digital_clock(uint16_t *frame, const Ui *ui, const struct tm *clock)
{
    char time_text[6] = "--:--";
    if (clock) {
        const int hour = ui->prefs.hours12 ? (clock->tm_hour + 11) % 12 + 1 : clock->tm_hour;
        time_text[0] = (char)('0' + hour / 10);
        time_text[1] = (char)('0' + hour % 10);
        time_text[3] = (char)('0' + clock->tm_min / 10);
        time_text[4] = (char)('0' + clock->tm_min % 10);
        const char *period = ui->prefs.hours12 ? (clock->tm_hour < 12 ? "AM" : "PM") : "";
        if (ui->prefs.seconds) {
            char detail[20];
            snprintf(detail, sizeof(detail), "%s%s%02d", period, *period ? " · " : "", clock->tm_sec);
            center(frame, detail, 120, 176, 1, GOLD);
        } else if (*period) {
            center(frame, period, 120, 176, 1, GOLD);
        }
    }
    clock_digit(frame, time_text[0], 17, 87);
    clock_digit(frame, time_text[1], 66, 87);
    circle(frame, 120, 114, 4, 4, GOLD);
    circle(frame, 120, 137, 4, 4, GOLD);
    clock_digit(frame, time_text[3], 131, 87);
    clock_digit(frame, time_text[4], 180, 87);
}

static void next_reminder(uint16_t *frame, const char *label, time_t utc, time_t local, int y)
{
    const time_t occurrence = utc + 8 * 3600;
    const unsigned seconds = (unsigned)(occurrence % 86400);
    char text[40];
    if (occurrence / 86400 == local / 86400) {
        snprintf(text, sizeof(text), "%s %02u:%02u", label, seconds / 3600, seconds / 60 % 60);
    } else {
        char date[11];
        alarm_date_format((uint16_t)(occurrence / 86400), date);
        snprintf(text, sizeof(text), "%s %s %02u:%02u", label, date[0] ? date + 5 : "",
                 seconds / 3600, seconds / 60 % 60);
    }
    center(frame, text, 120, y, 1, GOLD);
}

static void standby_playback(uint16_t *frame, const Ui *ui, const uint8_t *font, const char *title)
{
    const int y = 268;
    const unsigned remaining = ui_play_remaining_minutes(ui);
    int right = 205;
    rounded(frame, 24, y - 3, 192, 24, 9, PANEL, EDGE, OUTLINE);
    icon(frame, ui->return_screen == UI_RADIO ? ICON_RADIO : ICON_MUSIC, 38, y + 9, 14, MINT);
    if (remaining) {
        char timer[24];
        snprintf(timer, sizeof(timer), "剩 %u 分", remaining);
        const int timer_x = right - caption_width(font, timer);
        font_line(frame, font, timer, timer_x, right, y, GOLD);
        right = timer_x - 6;
    }
    if (*font_line(NULL, font, title, 50, right, y, CREAM)) {
        const int ellipsis_x = right - measure("...", 1);
        font_line(frame, font, title, 50, ellipsis_x, y, CREAM);
        text_at(frame, "...", ellipsis_x, y, 1, CREAM);
    } else {
        font_line(frame, font, title, 50, right, y, CREAM);
    }
}

static void clock_view(uint16_t *frame, const Ui *ui, const struct tm *clock, time_t local, bool playing)
{
    static const char *const weekdays[] = {"星期日", "星期一", "星期二", "星期三", "星期四", "星期五", "星期六"};
    char date_text[48] = "等待网络授时";
    if (clock) {
        snprintf(date_text, sizeof(date_text), "%d年%d月%d日 %s", clock->tm_year + 1900,
                 clock->tm_mon + 1, clock->tm_mday, weekdays[clock->tm_wday]);
    }
    if (ui->prefs.alarms) icon(frame, ICON_CLOCK, 91, 24, 18, GOLD);
    if (ui->prefs.chime) icon(frame, ICON_BELL, 120, 24, 18, GOLD);
    if (ui->prefs.prompts) icon(frame, ICON_SPEECH, 149, 24, 18, GOLD);
    const int date_y = ui->prefs.analog ? (playing ? 208 : 226) : 202;
    if (ui->prefs.analog) {
        const int cy = playing ? 115 : 128;
        circle(frame, 120, cy, 83, 2, OUTLINE);
        for (int tick = 0; tick < 12; ++tick) {
            float angle = tick * 0.523598776f;
            float sx = sinf(angle), sy = cosf(angle);
            line(frame, 120 + (int)(78 * sx), cy - (int)(78 * sy), 120 + (int)(72 * sx), cy - (int)(72 * sy), MUTED);
        }
        center(frame, "12", 120, cy - 69, 1, CREAM); center(frame, "3", 181, cy - 9, 1, CREAM);
        center(frame, "6", 120, cy + 53, 1, CREAM); center(frame, "9", 59, cy - 9, 1, CREAM);
        if (clock) {
            clock_hand(frame, cy, 41, (clock->tm_hour % 12) * 30 + clock->tm_min / 2.0f, CREAM);
            clock_hand(frame, cy, 57, clock->tm_min * 6 + clock->tm_sec / 10.0f, CREAM);
            if (ui->prefs.seconds) clock_hand(frame, cy, 65, clock->tm_sec * 6.0f, CORAL);
            circle(frame, 120, cy, 3, 3, CREAM);
        }
    } else {
        digital_clock(frame, ui, clock);
    }
    center(frame, date_text, 120, date_y, 1, MUTED);
    bool has_alarm = clock && ui->next_alarm.at;
    if (has_alarm) next_reminder(frame, "闹钟", ui->next_alarm.at, local, date_y + 18);
    if (clock && ui->next_prompt.at) {
        next_reminder(frame, "提示", ui->next_prompt.at, local, date_y + (has_alarm ? 36 : 18));
    }
}

static void photo(uint16_t *frame, const Ui *ui, const UiDisplayData *data)
{
    const bool uploaded = ui->photo >= UI_PHOTO_COUNT;
    const uint8_t *source = uploaded ? data->album_pixels : data->photos[ui->photo];
    if (ui->screen == UI_GALLERY) {
        if (uploaded) {
            const char *name = ui->album.entries[ui->photo - UI_PHOTO_COUNT].name;
            font_line(frame, data->caption_font, name, 30, 210, 35, TEXT);
        }
        const char *help = ui->picking_photo ? "上键选定" : ui->gallery_saved_until ? "已设为待机图片"
                                                   : "短按返回 · 长按设为待机";
        if (!ui->gallery_confirm) font_line(frame, data->caption_font, help, 30, 210, 234, GOLD);
    }
    if (!source) {
        center(frame, "图片未就绪", 120, 129, 1, MUTED);
        return;
    }
    if (ui->photo == 2) source += (ui->now / GIF_FRAME_MS % GIF_FRAMES) * PHOTO_SIZE * PHOTO_SIZE * 2;
    for (int y = 0; y < PHOTO_SIZE; ++y) {
        for (int x = 0; x < PHOTO_SIZE; ++x) {
            int index = (y * PHOTO_SIZE + x) * 2;
            frame[(y + 53) * LCD_WIDTH + x + 30] = source[index] | (uint16_t)(source[index + 1] << 8);
        }
    }
}

static void gallery_confirmation(uint16_t *frame, const Ui *ui, const uint8_t *font)
{
    rounded(frame, 18, 155, 204, 95, 11, PANEL, PANEL, OUTLINE);
    font_line(frame, font, "设为固定待机图片？", 52, 215, 168, TEXT);
    for (unsigned i = 0; i < 2; ++i) {
        choice(frame, ui_choice(ui, i, NULL, 0), 25 + i * 96, 200, 92, 36, ui->focus == i, false);
    }
}

static int eye_pulse(uint64_t age, unsigned start, unsigned duration, int distance)
{
    if (age < start || age - start >= duration) return 0;
    const float wave = sinf(3.14159265f * (float)(age - start) / (float)duration);
    return (int)roundf(distance * wave * wave);
}

static uint16_t background_color(int y)
{
    const unsigned light = (unsigned)larger(0, 16 - abs(y - 103) / 10);
    return mix(EDGE, GLOW, light);
}

static void robot_eyes(uint16_t *frame, const Ui *ui)
{
    static const struct {
        int height[2];
        uint16_t color;
    } expression[] = {
        [AI_IDLE] = {{36, 36}, GOLD},
        [AI_CONNECTING] = {{30, 30}, MUTED},
        [AI_BINDING] = {{36, 36}, GOLD},
        [AI_LISTEN] = {{42, 42}, MINT},
        [AI_THINK] = {{32, 38}, RGB(167, 204, 238)},
        [AI_REPLY] = {{30, 30}, HONEY},
        [AI_OFFLINE] = {{10, 10}, OUTLINE},
        [AI_ERROR] = {{26, 26}, CORAL},
    };

    const UiDialogue dialogue = ui->dialogue;
    const uint64_t age = ui->now - ui->dialogue_at;
    const uint16_t color = expression[dialogue].color;
    const uint16_t top = mix(color, CREAM, 5);
    const uint16_t bottom = mix(color, EDGE, 3);
    for (int eye = 0; eye < 2; ++eye) {
        int center_x = 76 + eye * 88;
        int center_y = 96;
        int height = expression[dialogue].height[eye];
        const int width = 66;
        switch (dialogue) {
        case AI_IDLE:
            if (ui->eye_idle_at && ui->now >= ui->eye_idle_at) {
                const uint64_t idle_age = ui->now - ui->eye_idle_at;
                if (ui->eye_gesture == UI_EYE_BLINK) height += eye_pulse(idle_age, 220, 300, -30);
                else if (ui->eye_gesture == UI_EYE_DROWSY) {
                    height += eye_pulse(idle_age, 100, 960, -17);
                    center_y += eye_pulse(idle_age, 100, 960, 4);
                } else {
                    const int direction = ui->eye_gesture == UI_EYE_LEFT ? -1 : 1;
                    center_x += eye_pulse(idle_age, 0, UI_EYE_IDLE_MS, direction * 11);
                    height += eye_pulse(idle_age, 0, UI_EYE_IDLE_MS, (eye == (direction > 0)) ? 3 : -5);
                }
            }
            break;
        case AI_CONNECTING:
            height += eye_pulse(age, 0, UI_EYE_WAKE_MS, 19);
            center_y += eye_pulse(age, 0, UI_EYE_WAKE_MS, -6);
            break;
        case AI_LISTEN:
            height += eye_pulse(age % 2300, 0, 2300, 4);
            center_y += eye_pulse(age, 0, 620, -6);
            break;
        case AI_THINK:
            center_y = 100 - eye * 8 + eye_pulse(age % 2400, 0, 2400, -4);
            center_x += eye_pulse(age % 2400, 0, 2400, 7);
            break;
        case AI_REPLY:
            height += eye_pulse(age, 0, UI_EYE_REPLY_MS, -3);
            break;
        default: break;
        }
        rounded(frame, center_x - width / 2, center_y - height / 2, width, height,
                smaller(14, height / 2), top, bottom, color);
    }
}

void ui_render_eyes(uint16_t *frame, const Ui *ui)
{
    rectangle(frame, 0, UI_EYES_TOP, LCD_WIDTH, UI_EYES_BOTTOM - UI_EYES_TOP, AI_BACKGROUND);
    robot_eyes(frame, ui);
}

static void dialogue_status(uint16_t *frame, const char *status)
{
    enum { STATUS_HEIGHT = 16 };
    int x = LCD_WIDTH - FOOTER_INSET;
    for (const char *text = status; *text;) {
        const Glyph *glyph = find_glyph(next_code(&text));
        x -= (glyph->width * STATUS_HEIGHT + FONT_HEIGHT - 1) / FONT_HEIGHT;
    }
    while (*status) {
        const Glyph *glyph = find_glyph(next_code(&status));
        const int width = (glyph->width * STATUS_HEIGHT + FONT_HEIGHT - 1) / FONT_HEIGHT;
        for (int row = 0; row < STATUS_HEIGHT; ++row) {
            const unsigned top = glyph_rows[glyph->offset + (4 * row + 1) * FONT_HEIGHT / (4 * STATUS_HEIGHT)];
            const unsigned bottom = glyph_rows[glyph->offset + (4 * row + 3) * FONT_HEIGHT / (4 * STATUS_HEIGHT)];
            for (int col = 0; col < width; ++col) {
                const int left = (4 * col + 1) * glyph->width / (4 * width);
                const int right = (4 * col + 3) * glyph->width / (4 * width);
                const unsigned coverage = ((top >> left) & 1) + ((top >> right) & 1) +
                                          ((bottom >> left) & 1) + ((bottom >> right) & 1);
                uint16_t *dst = &frame[(FOOTER_TEXT_Y + row) * LCD_WIDTH + x + col];
                *dst = mix(*dst, TEXT, (unsigned)smaller(16, 6 * (int)coverage));
            }
        }
        x += width;
    }
}

static void content(uint16_t *frame, const Ui *ui, const UiDisplayData *data)
{
    switch (ui->screen) {
    case UI_AI: {
        const char *const words[] = {
            [AI_IDLE] = "待命", [AI_CONNECTING] = "连接中", [AI_BINDING] = "等待绑定",
            [AI_LISTEN] = "聆听", [AI_THINK] = "思考", [AI_REPLY] = "回复",
            [AI_OFFLINE] = "网络离线", [AI_ERROR] = "对话失败",
        };
        dialogue_status(frame, words[ui->dialogue]);
        if (ui->volume_overlay) {
            volume_overlay(frame, ui);
            break;
        }
        const bool has_captions = ui->captions.user[0] || ui->captions.assistant[0];
        robot_eyes(frame, ui);
        if (ui->dialogue == AI_BINDING) {
            center(frame, "xiaozhi.me", 120, 151, 1, TEXT);
            center(frame, ui->voice_code, 120, 174, 1, GOLD);
        } else if (ui->dialogue == AI_OFFLINE) {
            center(frame, "请先连接 Wi-Fi", 120, 151, 1, TEXT);
        } else if (has_captions) {
            const int user_height = caption(frame, data->caption_font, "你", ui->captions.user, 138, MINT,
                                            (ui->now - ui->user_caption_at) / UI_VOICE_PAGE_MS);
            const int reply_y = 138 + (user_height ? user_height + 6 : 0);
            caption(frame, data->caption_font, "小智", ui->captions.assistant, reply_y, GOLD,
                    (ui->now - ui->assistant_caption_at) / UI_VOICE_PAGE_MS);
        }
        const char *keys = ui->dialogue == AI_LISTEN ? "上键结束说话 · 下键返回" :
                           ui->voice_active ? "上键取消 · 下键返回" :
                           ui->dialogue == AI_ERROR ? "上键重试 · 下键返回" : "上键对话 · 下键返回";
        center(frame, keys, 120, 223, 1, MUTED);
        center(frame, "长按音量", 120, 241, 1, MUTED);
        break;
    }
    case UI_WIFI: case UI_WEB: access_page(frame, ui, data); break;
    case UI_BRIGHTNESS: case UI_VOLUME: case UI_ALBUM_BRIGHTNESS: case UI_ALARM_VOLUME: {
        int level = ui->level;
        char value[12];
        snprintf(value, sizeof(value), "%d%%", level);
        center(frame, value, 120, 102, 2, GOLD);
        level_meter(frame, 151, (unsigned)level);
        center(frame, "中键减 · 下键加", 120, 181, 1, TEXT);
        if (ui->screen == UI_ALARM_VOLUME) {
            center(frame, ui->alarm_preview_until ? "试听中 · 长按停止" : "长按上键试听",
                   120, 205, 1, TEXT);
        }
        center(frame, "上键确认返回", 120, 229, 1, GOLD);
        break;
    }
    case UI_GALLERY:
        photo(frame, ui, data);
        if (ui->gallery_confirm) gallery_confirmation(frame, ui, data->caption_font);
        break;
    case UI_ALARMS: case UI_PROMPTS: reminder_options(frame, ui, data->caption_font); break;
    case UI_REMINDER:
        if (ui->reminder_source == UI_ALARMS) {
            alarm_info(frame, &ui->alarms.slots[ui->reminder_slot], data->caption_font, false);
        } else {
            prompt_info(frame, &ui->prompts.slots[ui->reminder_slot], data->caption_font);
            const char *help = !ui->prefs.volume ? "系统音量为 0"
                               : ui->prompt_preview_active ? "试听中 · 长按停止" : "长按上键试听";
            font_line(frame, data->caption_font, help, 58, 226, 252, GOLD);
        }
        if (ui->reminder_save_failed) font_line(frame, data->caption_font, "保存失败，请重试", 61, 224, 35, CORAL);
        const int buttons_y = ui->reminder_source == UI_PROMPTS ? 218 : 224;
        for (unsigned i = 0; i < 2; ++i) {
            choice(frame, ui_choice(ui, i, NULL, 0), 14 + i * 108, buttons_y, 104, 32, ui->focus == i, false);
        }
        break;
    case UI_RESTART: case UI_SHUTDOWN:
        center(frame, ui->screen == UI_SHUTDOWN ? "确认关机？" : "确认重启？", 120, 121, 1, CORAL);
        for (unsigned index = 0; index < 2; ++index) {
            choice(frame, ui_choice(ui, index, NULL, 0), 14 + index * 108, 207, 104, 45, ui->focus == index, index == 1);
        }
        break;
    default: options(frame, ui, data->caption_font);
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
    if (ui->alarm_until) {
        rectangle(frame, 0, 0, LCD_WIDTH, LCD_HEIGHT, EDGE);
        alarm_info(frame, &ui->ringing_alarm, data->caption_font, true);
        return;
    }
    if (ui->screen == UI_AI) {
        rectangle(frame, 0, 0, LCD_WIDTH, LCD_HEIGHT, AI_BACKGROUND);
    } else {
        for (int y = 0; y < LCD_HEIGHT; ++y) {
            rectangle(frame, 0, y, LCD_WIDTH, 1, ui->screen == UI_OFF || ui->screen == UI_STANDBY_PHOTO
                       ? 0 : clock_screen ? EDGE : background_color(y));
        }
    }
    if (ui->screen == UI_OFF) return;
    const char *playing = ui_standby_playback_title(ui);
    if (ui->screen == UI_SPLASH) {
        center(frame, "boilon", 120, 107, 3, CREAM);
        center(frame, "JC-02", 120, 169, 1, MUTED);
    } else if (clock_screen) clock_view(frame, ui, clock, utc, playing != NULL);
    else if (ui->screen == UI_STANDBY_PHOTO) photo(frame, ui, data);
    else {
        draw_frame(frame, ui, clock, data->battery);
        if (ui_is_menu(ui->screen)) {
            menu(frame, ui, data->caption_font);
            if (ui->screen == UI_RADIO) radio_summary(frame, ui, data->caption_font);
            else if (ui->screen == UI_LOCAL) music_summary(frame, ui, data->caption_font);
        } else content(frame, ui, data);
    }
    if (playing) standby_playback(frame, ui, data->caption_font, playing);
}
