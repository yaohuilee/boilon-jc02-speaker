#pragma once

#include <stdint.h>

enum { MUSIC_TRACK_LIMIT = 64, MUSIC_TITLE_BYTES = 80 };

typedef enum { MUSIC_READY, MUSIC_CARD_ERROR } MusicMedia;
typedef enum { MUSIC_STOPPED, MUSIC_STARTING, MUSIC_PLAYING, MUSIC_FAILED } MusicPlayback;

typedef struct {
    MusicMedia state;
    unsigned count;
    char titles[MUSIC_TRACK_LIMIT][MUSIC_TITLE_BYTES];
} MusicCatalog;
