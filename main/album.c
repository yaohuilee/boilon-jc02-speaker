#include "album.h"

#include <dirent.h>
#include <errno.h>
#include <inttypes.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static TaskHandle_t worker;
static SemaphoreHandle_t lock;
static atomic_uint wanted_id, scan_revision;
static uint32_t published_id;
static unsigned catalog_revision, frame_revision;
static AlbumCatalog published_catalog;
static uint8_t *published_pixels, *read_pixels;

static unsigned read16(const uint8_t *bytes)
{
    return bytes[0] | (unsigned)bytes[1] << 8;
}

void album_path(char path[ALBUM_PATH_BYTES], uint32_t id, const char *extension)
{
    snprintf(path, ALBUM_PATH_BYTES, ALBUM_DIRECTORY "/%08" PRIX32 ".%s", id, extension);
}

bool album_read_header(const uint8_t header[ALBUM_HEADER_BYTES], size_t size, AlbumImage *image)
{
    if (memcmp(header, "JCA1", 4)) return false;
    image->type = header[4];
    image->name_size = header[5];
    image->frames = read16(header + 6);
    image->original_size = read16(header + 8) | read16(header + 10) << 16;
    return image->type >= 1 && image->type <= 3 &&
           image->name_size > 0 && image->name_size < ALBUM_NAME_BYTES &&
           image->original_size >= 8 && image->original_size <= ALBUM_ORIGINAL_LIMIT &&
           image->frames > 0 && image->frames <= ALBUM_FRAME_LIMIT &&
           (image->type == 3 || image->frames == 1) &&
           size == ALBUM_HEADER_BYTES + image->name_size + image->original_size + image->frames * ALBUM_FRAME_RECORD;
}

static bool valid_name(const char *name, unsigned length)
{
    for (unsigned i = 0; i < length;) {
        const unsigned first = (unsigned char)name[i++];
        if (first < 0x20 || first == 0x7f) return false;
        if (first < 0x80) continue;
        unsigned suffix;
        if (first >= 0xc2 && first <= 0xdf) suffix = 1;
        else if (first >= 0xe0 && first <= 0xef) suffix = 2;
        else if (first >= 0xf0 && first <= 0xf4) suffix = 3;
        else return false;
        if (i + suffix > length) return false;
        const unsigned next = (unsigned char)name[i];
        if ((first == 0xe0 && next < 0xa0) || (first == 0xed && next >= 0xa0) ||
            (first == 0xf0 && next < 0x90) || (first == 0xf4 && next >= 0x90)) return false;
        while (suffix--) {
            if (((unsigned char)name[i++] & 0xc0) != 0x80) return false;
        }
    }
    return true;
}

bool album_read_image(FILE *file, AlbumImage *image)
{
    uint8_t header[ALBUM_HEADER_BYTES], magic[8];
    if (fseek(file, 0, SEEK_END)) return false;
    const long size = ftell(file);
    if (size < ALBUM_HEADER_BYTES || fseek(file, 0, SEEK_SET) ||
        fread(header, 1, sizeof(header), file) != sizeof(header) ||
        !album_read_header(header, (size_t)size, image) ||
        fread(image->name, 1, image->name_size, file) != image->name_size ||
        !valid_name(image->name, image->name_size) ||
        fread(magic, 1, sizeof(magic), file) != sizeof(magic)) return false;
    image->name[image->name_size] = 0;
    bool valid = false;
    switch (image->type) {
    case 1: valid = !memcmp(magic, "\xff\xd8\xff", 3); break;
    case 2: valid = !memcmp(magic, "\x89PNG\r\n\x1a\n", 8); break;
    case 3: valid = !memcmp(magic, "GIF87a", 6) || !memcmp(magic, "GIF89a", 6); break;
    }
    return valid && fseek(file, ALBUM_HEADER_BYTES + image->name_size, SEEK_SET) == 0;
}

static int compare_entries(const void *a, const void *b)
{
    const AlbumEntry *left = a, *right = b;
    const int order = strcmp(left->name, right->name);
    return order ? order : (left->id > right->id) - (left->id < right->id);
}

// Caller holds a card lease throughout the directory traversal.
bool album_scan(AlbumCatalog *catalog)
{
    catalog->count = 0;
    DIR *directory = opendir(ALBUM_DIRECTORY);
    if (!directory) return errno == ENOENT;
    bool ok = true;
    while (catalog->count < ALBUM_LIMIT) {
        errno = 0;
        const struct dirent *entry = readdir(directory);
        if (!entry) {
            ok = errno == 0;
            break;
        }
        if (strlen(entry->d_name) != 12 || strcasecmp(entry->d_name + 8, ".jca")) continue;
        char *end;
        const unsigned long id = strtoul(entry->d_name, &end, 16);
        if (end != entry->d_name + 8 || id == 0) continue;
        char path[ALBUM_PATH_BYTES];
        album_path(path, id, "jca");
        FILE *file = fopen(path, "rb");
        if (!file) continue;
        AlbumImage image;
        if (album_read_image(file, &image)) {
            AlbumEntry *photo = &catalog->entries[catalog->count++];
            photo->id = id;
            strcpy(photo->name, image.name);
        }
        fclose(file);
    }
    closedir(directory);
    qsort(catalog->entries, catalog->count, sizeof(catalog->entries[0]), compare_entries);
    return ok;
}

static void publish_frame(uint32_t id)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    if (id) {
        uint8_t *previous = published_pixels;
        published_pixels = read_pixels;
        read_pixels = previous;
    }
    published_id = id;
    ++frame_revision;
    xSemaphoreGive(lock);
}

static void album_worker(void *context)
{
    uint32_t selected = 0;
    unsigned scanned = 0, index = 0;
    AlbumImage image;
    FILE *file = NULL;
    bool leased = false;
    TickType_t deadline = 0;
    for (;;) {
        const unsigned scan = atomic_load(&scan_revision);
        const uint32_t requested = atomic_load(&wanted_id);
        if (scan != scanned) {
            AlbumCatalog catalog = {0};
            if (sd_card_acquire() == ESP_OK) {
                if (!album_scan(&catalog)) catalog.count = 0;
                sd_card_release();
            }
            xSemaphoreTake(lock, portMAX_DELAY);
            published_catalog = catalog;
            ++catalog_revision;
            xSemaphoreGive(lock);
            scanned = scan;
        }
        if (requested != selected) {
            if (file) fclose(file);
            if (leased) sd_card_release();
            file = NULL;
            leased = false;
            selected = requested;
            if (selected) {
                leased = sd_card_acquire() == ESP_OK;
                if (leased) {
                    char path[ALBUM_PATH_BYTES];
                    album_path(path, selected, "jca");
                    file = fopen(path, "rb");
                }
                if (file && !album_read_image(file, &image)) {
                    fclose(file);
                    file = NULL;
                }
            }
            if (!file) publish_frame(0);
            index = 0;
            deadline = xTaskGetTickCount();
        }
        TickType_t wait = portMAX_DELAY;
        if (file) {
            const int32_t remaining = (int32_t)(deadline - xTaskGetTickCount());
            if (remaining > 0) {
                wait = (TickType_t)remaining;
            } else {
                const TickType_t started = xTaskGetTickCount();
                uint8_t delay[2];
                const long offset = ALBUM_HEADER_BYTES + image.name_size + image.original_size + index * ALBUM_FRAME_RECORD;
                const bool ok = !fseek(file, offset, SEEK_SET) && fread(delay, 1, sizeof(delay), file) == sizeof(delay) &&
                                fread(read_pixels, 1, ALBUM_FRAME_BYTES, file) == ALBUM_FRAME_BYTES;
                publish_frame(ok ? selected : 0);
                if (ok && image.frames > 1) {
                    unsigned ms = read16(delay);
                    if (ms < 60) ms = 60;
                    if (ms > 10000) ms = 10000;
                    deadline = started + pdMS_TO_TICKS(ms);
                    index = (index + 1) % image.frames;
                    continue;
                }
                fclose(file);
                file = NULL;
            }
        }
        if (!file && leased) {
            sd_card_release();
            leased = false;
        }
        ulTaskNotifyTake(pdTRUE, wait);
    }
}

esp_err_t album_init(void)
{
    lock = xSemaphoreCreateMutex();
    published_pixels = heap_caps_malloc(ALBUM_FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    read_pixels = heap_caps_malloc(ALBUM_FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (lock && published_pixels && read_pixels &&
        xTaskCreate(album_worker, "album", 4096, NULL, 3, &worker) == pdPASS) return ESP_OK;
    free(published_pixels);
    free(read_pixels);
    if (lock) vSemaphoreDelete(lock);
    return ESP_ERR_NO_MEM;
}

void album_rescan(void)
{
    if (!worker) return;
    atomic_fetch_add(&scan_revision, 1);
    xTaskNotifyGive(worker);
}

void album_request(uint32_t id)
{
    if (worker && atomic_exchange(&wanted_id, id) != id) xTaskNotifyGive(worker);
}

unsigned album_catalog(unsigned seen, AlbumCatalog *catalog)
{
    if (!worker) return seen;
    xSemaphoreTake(lock, portMAX_DELAY);
    const unsigned ready = catalog_revision;
    if (seen != ready) *catalog = published_catalog;
    xSemaphoreGive(lock);
    return ready;
}

unsigned album_frame(uint32_t id, unsigned seen, uint8_t *pixels)
{
    if (!id || !worker) return 0;
    xSemaphoreTake(lock, portMAX_DELAY);
    const unsigned ready = published_id == id ? frame_revision : 0;
    if (ready && seen != ready) memcpy(pixels, published_pixels, ALBUM_FRAME_BYTES);
    xSemaphoreGive(lock);
    return ready;
}
