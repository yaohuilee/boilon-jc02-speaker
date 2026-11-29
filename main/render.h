#pragma once

#include <time.h>

#include "ui.h"

enum { LCD_WIDTH = 240, LCD_HEIGHT = 296 };
enum { UI_EYES_TOP = 56, UI_EYES_BOTTOM = 124 };

typedef struct {
    const char *web_url;
    const char *hotspot;
    const char *hotspot_password;
    const uint8_t *qr_modules;
    int qr_size;
    int battery;
    const uint8_t *photos[UI_PHOTO_COUNT];
    const uint8_t *album_pixels;
    unsigned album_frame;
    const uint8_t *caption_font;
} UiDisplayData;

void ui_render(uint16_t *frame, const Ui *ui, time_t clock, const UiDisplayData *data);
void ui_render_eyes(uint16_t *frame, const Ui *ui);
