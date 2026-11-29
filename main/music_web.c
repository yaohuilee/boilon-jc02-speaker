#include "music_web.h"

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "board/sd_card.h"
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "music.h"
#include "music_files.h"
#include "web_ui.h"

#define MUSIC_UPLOAD_DIR SD_CARD_PATH "/Music"
static const char upload_part[] = MUSIC_UPLOAD_DIR "/.jc02-upload.part";
static bool (*authorized)(httpd_req_t *);
extern const char script_start[] asm("_binary_music_js_start");
extern const char script_end[] asm("_binary_music_js_end");

enum { FILE_TOKEN_BYTES = 27, TRANSFER_BYTES = 4096 };

static esp_err_t reply(httpd_req_t *request, const char *status, const char *message)
{
    httpd_resp_set_status(request, status);
    httpd_resp_set_type(request, "text/plain; charset=utf-8");
    return httpd_resp_sendstr(request, message);
}

static esp_err_t denied(httpd_req_t *request)
{
    return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, NULL);
}

static void headers(httpd_req_t *request)
{
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
}

static esp_err_t page(httpd_req_t *request)
{
    return authorized(request) ? web_ui_music(request) : denied(request);
}

static esp_err_t script(httpd_req_t *request)
{
    if (!authorized(request)) return denied(request);
    headers(request);
    httpd_resp_set_type(request, "text/javascript; charset=utf-8");
    return httpd_resp_send(request, script_start, script_end - script_start);
}

static bool file_token(const char *path, struct stat *entry, char id[FILE_TOKEN_BYTES])
{
    if (stat(path, entry) != 0 || !S_ISREG(entry->st_mode)) return false;
    snprintf(id, FILE_TOKEN_BYTES, "%08" PRIx32 "-%08" PRIx32 "-%08" PRIx32,
             music_file_id(path), (uint32_t)entry->st_size, (uint32_t)entry->st_mtime);
    return true;
}

static MusicFiles *read_files(void)
{
    MusicFiles *files = heap_caps_malloc(sizeof(*files), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!files || music_files_scan(files, NULL, NULL)) return files;
    free(files);
    return NULL;
}

static bool append_file(cJSON *rows, const char *path)
{
    struct stat entry;
    char id[FILE_TOKEN_BYTES];
    if (!file_token(path, &entry, id)) return true;
    const char *relative = path + sizeof(SD_CARD_PATH);
    const char *name = strrchr(path, '/') + 1;
    char folder[MUSIC_PATH_BYTES];
    const size_t length = name > relative ? name - relative - 1 : 0;
    memcpy(folder, relative, length);
    folder[length] = 0;
    cJSON *row = cJSON_CreateObject();
    if (!row) return false;
    const bool ok = cJSON_AddStringToObject(row, "id", id) && cJSON_AddStringToObject(row, "name", name) &&
                    cJSON_AddStringToObject(row, "folder", folder) && cJSON_AddNumberToObject(row, "bytes", entry.st_size) &&
                    cJSON_AddItemToArray(rows, row);
    if (!ok) cJSON_Delete(row);
    return ok;
}

static esp_err_t list(httpd_req_t *request)
{
    if (!authorized(request)) return denied(request);
    headers(request);
    if (sd_card_acquire() != ESP_OK) return reply(request, "503 Service Unavailable", "无法读取 microSD 卡。");
    MusicFiles *files = read_files();
    cJSON *rows = files ? cJSON_CreateArray() : NULL;
    bool ok = rows != NULL;
    for (unsigned i = 0; ok && i < files->count; ++i) ok = append_file(rows, files->paths[i]);
    sd_card_release();
    free(files);
    char *text = ok ? cJSON_PrintUnformatted(rows) : NULL;
    cJSON_Delete(rows);
    if (!text) return reply(request, "500 Internal Server Error", "无法读取音乐列表。");
    httpd_resp_set_type(request, "application/json; charset=utf-8");
    const esp_err_t result = httpd_resp_sendstr(request, text);
    cJSON_free(text);
    return result;
}

static int hex(char value)
{
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    return -1;
}

static bool get_name(httpd_req_t *request, char name[MUSIC_FILE_NAME_BYTES])
{
    char encoded[2 * MUSIC_FILE_NAME_BYTES];
    if (httpd_req_get_hdr_value_str(request, "X-Music-Name", encoded, sizeof(encoded)) != ESP_OK) return false;
    const size_t length = strlen(encoded);
    if (!length || length % 2) return false;
    for (size_t i = 0; i < length / 2; ++i) {
        const int high = hex(encoded[i * 2]), low = hex(encoded[i * 2 + 1]);
        if (high < 0 || low < 0 || !(high || low)) return false;
        name[i] = high * 16 + low;
    }
    name[length / 2] = 0;
    return music_file_name_valid(name);
}

static const char *find_file(const MusicFiles *files, const char *id)
{
    const char *result = NULL;
    for (unsigned i = 0; i < files->count; ++i) {
        struct stat entry;
        char token[FILE_TOKEN_BYTES];
        if (!file_token(files->paths[i], &entry, token) || strcmp(token, id)) continue;
        if (result) return NULL;
        result = files->paths[i];
    }
    return result;
}

static esp_err_t rename_track(httpd_req_t *request, const char *path, const char *name)
{
    const char *old_name = strrchr(path, '/') + 1;
    if (!strcmp(old_name, name)) return reply(request, "200 OK", "文件名已保存。");
    char destination[MUSIC_PATH_BYTES];
    const size_t prefix = old_name - path;
    if (prefix + strlen(name) >= sizeof(destination)) return reply(request, "400 Bad Request", "文件路径过长。");
    memcpy(destination, path, prefix);
    strcpy(destination + prefix, name);
    struct stat existing;
    if (stat(destination, &existing) == 0) return reply(request, "409 Conflict", "同一目录已存在同名文件。");
    if (errno != ENOENT || rename(path, destination) != 0) return reply(request, "500 Internal Server Error", "无法重命名文件。");
    return reply(request, "200 OK", "文件名已保存。");
}

static esp_err_t edit(httpd_req_t *request)
{
    if (!authorized(request)) return denied(request);
    headers(request);
    char operation[8], id[FILE_TOKEN_BYTES], name[MUSIC_FILE_NAME_BYTES];
    if (request->content_len || httpd_req_get_hdr_value_str(request, "X-Music-Action", operation, sizeof(operation)) != ESP_OK ||
        (strcmp(operation, "rename") && strcmp(operation, "delete")) ||
        httpd_req_get_hdr_value_str(request, "X-Music-Id", id, sizeof(id)) != ESP_OK || strlen(id) != sizeof(id) - 1 ||
        (!strcmp(operation, "rename") && !get_name(request, name))) {
        return reply(request, "400 Bad Request", "文件名或操作无效。");
    }
    if (sd_card_acquire() != ESP_OK) return reply(request, "503 Service Unavailable", "无法读取 microSD 卡。");
    MusicFiles *files = read_files();
    const char *path = files ? find_file(files, id) : NULL;
    esp_err_t result;
    if (!files) result = reply(request, "500 Internal Server Error", "无法读取音乐列表。");
    else if (!path) result = reply(request, "409 Conflict", "曲目已变更，请刷新列表后重试。");
    else if (!strcmp(operation, "rename")) result = rename_track(request, path, name);
    else if (unlink(path) == 0) result = reply(request, "200 OK", "已删除曲目。");
    else result = reply(request, "500 Internal Server Error", "无法删除文件。");
    free(files);
    sd_card_release();
    return result;
}

static esp_err_t receive_upload(httpd_req_t *request, const char *path)
{
    char *buffer = malloc(TRANSFER_BYTES);
    FILE *file = buffer ? fopen(upload_part, "wb") : NULL;
    bool ok = file != NULL;
    size_t left = request->content_len;
    while (ok && left && authorized(request)) {
        const int received = httpd_req_recv(request, buffer, left < TRANSFER_BYTES ? left : TRANSFER_BYTES);
        if (received <= 0 || fwrite(buffer, 1, received, file) != (size_t)received) ok = false;
        else left -= received;
    }
    if (file && fclose(file) != 0) ok = false;
    free(buffer);
    const esp_err_t checked = ok && !left && authorized(request) ? music_check_mp3(upload_part) : ESP_FAIL;
    if (checked == ESP_OK && authorized(request) && rename(upload_part, path) == 0) {
        return reply(request, "200 OK", "已上传到 microSD。");
    }
    unlink(upload_part);
    return checked == ESP_ERR_NOT_SUPPORTED
        ? reply(request, "415 Unsupported Media Type", "设备无法解码这个 MP3。")
        : reply(request, "500 Internal Server Error", "上传未完成，请检查网络和 microSD 可用空间。");
}

static esp_err_t upload(httpd_req_t *request)
{
    if (!authorized(request)) return denied(request);
    headers(request);
    char name[MUSIC_FILE_NAME_BYTES], type[32];
    if (httpd_req_get_hdr_value_str(request, "Content-Type", type, sizeof(type)) != ESP_OK ||
        strcmp(type, "application/octet-stream") || !get_name(request, name)) {
        return reply(request, "400 Bad Request", "请选择文件名有效的 MP3。");
    }
    if (!request->content_len || request->content_len > MUSIC_UPLOAD_LIMIT) {
        return reply(request, "413 Content Too Large", "MP3 必须大于 0 字节且不超过 16 MiB。");
    }
    if (sd_card_acquire() != ESP_OK) return reply(request, "503 Service Unavailable", "无法读取 microSD 卡。");
    MusicFiles *files = read_files();
    const unsigned count = files ? files->count : 0;
    const bool scanned = files != NULL;
    free(files);
    char path[sizeof(MUSIC_UPLOAD_DIR) + MUSIC_FILE_NAME_BYTES];
    snprintf(path, sizeof(path), MUSIC_UPLOAD_DIR "/%s", name);
    struct stat existing;
    esp_err_t result;
    if (!scanned) result = reply(request, "500 Internal Server Error", "无法读取音乐列表。");
    else if (count >= MUSIC_TRACK_LIMIT) result = reply(request, "409 Conflict", "音箱最多管理 64 首曲目。");
    else if (mkdir(MUSIC_UPLOAD_DIR, 0755) != 0 && errno != EEXIST) {
        result = reply(request, "500 Internal Server Error", "无法创建 Music 目录。");
    } else if (stat(path, &existing) == 0) result = reply(request, "409 Conflict", "Music 目录已存在同名文件。");
    else if (errno != ENOENT) result = reply(request, "500 Internal Server Error", "无法访问 Music 目录。");
    else result = receive_upload(request, path);
    sd_card_release();
    return result;
}

esp_err_t music_web_register(httpd_handle_t server, bool (*authorize)(httpd_req_t *))
{
    authorized = authorize;
    const httpd_uri_t handlers[] = {
        {.uri = "/music", .method = HTTP_GET, .handler = page},
        {.uri = "/music.js", .method = HTTP_GET, .handler = script},
        {.uri = "/music/files", .method = HTTP_GET, .handler = list},
        {.uri = "/music/files", .method = HTTP_POST, .handler = upload},
        {.uri = "/music/edit", .method = HTTP_POST, .handler = edit},
    };
    for (unsigned i = 0; i < sizeof(handlers) / sizeof(*handlers); ++i) {
        const esp_err_t result = httpd_register_uri_handler(server, &handlers[i]);
        if (result != ESP_OK) return result;
    }
    return ESP_OK;
}
