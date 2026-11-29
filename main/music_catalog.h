#pragma once

#include <stdint.h>

enum { MUSIC_TRACK_LIMIT = 64, MUSIC_TITLE_BYTES = 80 };

typedef enum { MUSIC_READY, MUSIC_CARD_ERROR } MusicMedia;
typedef enum { MUSIC_STOPPED, MUSIC_STARTING, MUSIC_PLAYING, MUSIC_FAILED, MUSIC_FINISHED } MusicPlayback;
typedef enum { MUSIC_SEQUENCE, MUSIC_LOOP_LIST, MUSIC_LOOP_ONE, MUSIC_MODE_COUNT } MusicMode;

typedef struct {
    uint32_t last_track_id;
    uint8_t mode;
} MusicPrefs;

typedef struct {
    MusicMedia state;
    unsigned count;
    uint32_t ids[MUSIC_TRACK_LIMIT];
    char titles[MUSIC_TRACK_LIMIT][MUSIC_TITLE_BYTES];
} MusicCatalog;
