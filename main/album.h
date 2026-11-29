#pragma once

#include <stdbool.h>
#include <stdio.h>

#include "album_catalog.h"
#include "esp_err.h"
#include "sd_card.h"

#define ALBUM_DIRECTORY SD_CARD_PATH "/photos"

enum {
    ALBUM_HEADER_BYTES = 12,
    ALBUM_ORIGINAL_LIMIT = 2 * 1024 * 1024,
    ALBUM_FRAME_LIMIT = 60,
    ALBUM_PATH_BYTES = sizeof(ALBUM_DIRECTORY "/FFFFFFFF.tmp"),
    ALBUM_FRAME_RECORD = ALBUM_FRAME_BYTES + 2,
    ALBUM_UPLOAD_LIMIT = ALBUM_HEADER_BYTES + ALBUM_NAME_BYTES + ALBUM_ORIGINAL_LIMIT +
                         ALBUM_FRAME_LIMIT * ALBUM_FRAME_RECORD,
};

typedef struct {
    unsigned type, frames, original_size, name_size;
    char name[ALBUM_NAME_BYTES];
} AlbumImage;

void album_path(char path[ALBUM_PATH_BYTES], uint32_t id, const char *extension);
bool album_read_header(const uint8_t header[ALBUM_HEADER_BYTES], size_t size, AlbumImage *image);
bool album_read_image(FILE *file, AlbumImage *image);
bool album_scan(AlbumCatalog *catalog);
esp_err_t album_init(void);
void album_rescan(void);
void album_request(uint32_t id);
unsigned album_catalog(unsigned seen, AlbumCatalog *catalog);
unsigned album_frame(uint32_t id, unsigned seen, uint8_t *pixels);
