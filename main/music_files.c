#include "music_files.h"

#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "board/sd_card.h"
#include "esp_rom_crc.h"

typedef struct {
    MusicFiles *files;
    bool (*keep_scanning)(void *);
    void *context;
    char path[MUSIC_PATH_BYTES];
} MusicScan;

static bool mp3_name(const char *name, size_t length)
{
    return length > 4 && !strcasecmp(name + length - 4, ".mp3");
}

bool music_file_name_valid(const char *name)
{
    const size_t length = strlen(name);
    if (length >= MUSIC_FILE_NAME_BYTES || !mp3_name(name, length) ||
        name[0] == '.' || name[0] == ' ' || name[length - 5] == ' ') return false;
    for (const unsigned char *p = (const unsigned char *)name; *p; ++p) {
        if (*p < 32 || *p == 127 || strchr("/\\:*?\"<>|", *p)) return false;
    }
    return true;
}

uint32_t music_file_id(const char *path)
{
    const char *relative = path + sizeof(SD_CARD_PATH) - 1;
    const uint32_t id = esp_rom_crc32_le(0, (const uint8_t *)relative, strlen(relative));
    return id ? id : UINT32_MAX;
}

static bool scan_folder(MusicScan *scan, size_t length, unsigned depth)
{
    DIR *dir = opendir(scan->path);
    if (!dir) return false;
    bool ok = true;
    while (scan->files->count < MUSIC_TRACK_LIMIT && (!scan->keep_scanning || scan->keep_scanning(scan->context))) {
        errno = 0;
        const struct dirent *entry = readdir(dir);
        if (!entry) {
            ok = errno == 0;
            break;
        }
        if (entry->d_name[0] == '.') continue;
        const size_t name_size = strlen(entry->d_name);
        const size_t full_length = length + name_size + 1;
        if (full_length >= MUSIC_PATH_BYTES) continue;
        scan->path[length] = '/';
        memcpy(scan->path + length + 1, entry->d_name, name_size + 1);
        if (entry->d_type == DT_DIR) {
            if (depth < 8) ok = scan_folder(scan, full_length, depth + 1);
        } else if (entry->d_type == DT_REG && mp3_name(entry->d_name, name_size)) {
            memcpy(scan->files->paths[scan->files->count++], scan->path, full_length + 1);
        }
        scan->path[length] = 0;
        if (!ok) break;
    }
    closedir(dir);
    return ok;
}

static int compare_paths(const void *a, const void *b)
{
    return strcmp(a, b);
}

bool music_files_scan(MusicFiles *out, bool (*keep_scanning)(void *), void *context)
{
    MusicScan scan = {.files = out, .keep_scanning = keep_scanning, .context = context, .path = SD_CARD_PATH};
    out->count = 0;
    if (!scan_folder(&scan, sizeof(SD_CARD_PATH) - 1, 0)) return false;
    qsort(out->paths, out->count, sizeof(out->paths[0]), compare_paths);
    return true;
}
