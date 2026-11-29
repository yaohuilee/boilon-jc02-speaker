#pragma once

#include <stdint.h>

enum { ALBUM_LIMIT = 16, ALBUM_NAME_BYTES = 64, ALBUM_SIDE = 180, ALBUM_FRAME_BYTES = ALBUM_SIDE * ALBUM_SIDE * 2 };

typedef struct {
    uint32_t id;
    char name[ALBUM_NAME_BYTES];
} AlbumEntry;

typedef struct {
    unsigned count;
    AlbumEntry entries[ALBUM_LIMIT];
} AlbumCatalog;
