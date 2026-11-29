#pragma once

#include <stdbool.h>

#include "music_catalog.h"

enum { MUSIC_PATH_BYTES = 1024, MUSIC_FILE_NAME_BYTES = 128, MUSIC_UPLOAD_LIMIT = 16 * 1024 * 1024 };

typedef struct {
    unsigned count;
    char paths[MUSIC_TRACK_LIMIT][MUSIC_PATH_BYTES];
} MusicFiles;

// The caller holds a microSD mount reference. A null callback runs a complete scan.
bool music_files_scan(MusicFiles *out, bool (*keep_scanning)(void *), void *context);
bool music_file_name_valid(const char *name);
uint32_t music_file_id(const char *path);
