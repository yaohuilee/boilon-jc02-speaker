#include "album_web.h"

#include <errno.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "album.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "web_ui.h"

extern const char page_start[] asm("_binary_album_html_start");
extern const char page_end[] asm("_binary_album_html_end");
extern const char script_start[] asm("_binary_album_js_start");
extern const char script_end[] asm("_binary_album_js_end");
extern const char gif_start[] asm("_binary_gifuct_js_start");
extern const char gif_end[] asm("_binary_gifuct_js_end");

static bool (*may_access)(httpd_req_t *);
static const char *const content_types[] = {"image/jpeg", "image/png", "image/gif"};
enum { BUFFER_BYTES = 4096 };

typedef struct {
    uint32_t fixed_id, ticket;
    unsigned fallback;
    bool standby_photo, rotate, saved;
} AlbumWebStatus;

static portMUX_TYPE standby_lock = portMUX_INITIALIZER_UNLOCKED;
static AlbumWebStatus standby_status;
static AlbumWebSelection pending_selection;
static uint32_t next_ticket;

AlbumWebSelection album_web_selection(void)
{
    portENTER_CRITICAL(&standby_lock);
    const AlbumWebSelection selection = pending_selection;
    portEXIT_CRITICAL(&standby_lock);
    return selection;
}

void album_web_publish(const Ui *ui, uint32_t completed, bool saved)
{
    portENTER_CRITICAL(&standby_lock);
    standby_status.fixed_id = ui->fixed_album_id;
    standby_status.fallback = ui->prefs.fixed_photo;
    standby_status.standby_photo = ui->prefs.standby_photo;
    standby_status.rotate = ui->prefs.album_rotate;
    if (completed) {
        standby_status.ticket = completed;
        standby_status.saved = saved;
        pending_selection = (AlbumWebSelection){0};
    }
    portEXIT_CRITICAL(&standby_lock);
}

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
    httpd_resp_set_hdr(request, "X-Frame-Options", "DENY");
}

static esp_err_t page(httpd_req_t *request)
{
    if (!may_access(request)) return denied(request);
    if (web_ui_start(request, WEB_UI_ALBUM, "相册") != ESP_OK ||
        httpd_resp_send_chunk(request, page_start, page_end - page_start) != ESP_OK) return ESP_FAIL;
    return web_ui_end(request);
}

static esp_err_t script(httpd_req_t *request)
{
    if (!may_access(request)) return denied(request);
    headers(request);
    httpd_resp_set_type(request, "text/javascript; charset=utf-8");
    const bool gif = strcmp(request->uri, "/gifuct.js") == 0;
    return gif ? httpd_resp_send(request, gif_start, gif_end - gif_start)
               : httpd_resp_send(request, script_start, script_end - script_start);
}

static esp_err_t list(httpd_req_t *request)
{
    if (!may_access(request)) return denied(request);
    headers(request);
    if (sd_card_acquire() != ESP_OK) return reply(request, "503 Service Unavailable", "无法读取 microSD 卡。");
    AlbumCatalog catalog;
    const bool ok = album_scan(&catalog);
    sd_card_release();
    if (!ok) return reply(request, "500 Internal Server Error", "无法读取相册目录。");

    // Each line is an eight-digit ID, a tab and a UTF-8 name without control characters.
    httpd_resp_set_type(request, "text/plain; charset=utf-8");
    for (unsigned i = 0; i < catalog.count; ++i) {
        char line[ALBUM_NAME_BYTES + 12];
        snprintf(line, sizeof(line), "%08" PRIX32 "\t%s\n", catalog.entries[i].id, catalog.entries[i].name);
        if (httpd_resp_sendstr_chunk(request, line) != ESP_OK) return ESP_FAIL;
    }
    return httpd_resp_send_chunk(request, NULL, 0);
}

static bool request_id(httpd_req_t *request, uint32_t *id, int *fallback)
{
    char query[24];
    if (httpd_req_get_url_query_str(request, query, sizeof(query)) != ESP_OK ||
        strlen(query) < 11 || memcmp(query, "id=", 3)) return false;
    if (fallback) *fallback = -1;
    if (query[11]) {
        if (!fallback || strlen(query + 11) != 11 || memcmp(query + 11, "&fallback=", 10) ||
            query[21] < '0' || query[21] >= '0' + UI_PHOTO_COUNT) return false;
        *fallback = query[21] - '0';
    }
    for (unsigned i = 3; i < 11; ++i) {
        const char c = query[i];
        if ((c < '0' || c > '9') && (c < 'A' || c > 'F')) return false;
    }
    *id = strtoul(query + 3, NULL, 16);
    return *id != 0;
}

static esp_err_t preview(httpd_req_t *request)
{
    if (!may_access(request)) return denied(request);
    headers(request);
    uint32_t id;
    if (!request_id(request, &id, NULL)) return denied(request);
    if (sd_card_acquire() != ESP_OK) return reply(request, "503 Service Unavailable", "无法读取 microSD 卡。");
    char path[ALBUM_PATH_BYTES];
    album_path(path, id, "jca");
    FILE *file = fopen(path, "rb");
    AlbumImage image;
    esp_err_t result;
    if (file && album_read_image(file, &image)) {
        char *buffer = malloc(BUFFER_BYTES);
        if (!buffer) {
            result = reply(request, "503 Service Unavailable", "设备内存不足，请稍后重试。");
        } else {
            httpd_resp_set_type(request, content_types[image.type - 1]);
            result = ESP_OK;
            for (size_t remaining = image.original_size; remaining && result == ESP_OK;) {
                const size_t count = remaining < BUFFER_BYTES ? remaining : BUFFER_BYTES;
                result = fread(buffer, 1, count, file) == count
                    ? httpd_resp_send_chunk(request, buffer, count) : ESP_FAIL;
                remaining -= count;
            }
            if (result == ESP_OK) result = httpd_resp_send_chunk(request, NULL, 0);
            free(buffer);
        }
    } else {
        result = denied(request);
    }
    if (file) fclose(file);
    sd_card_release();
    return result;
}

static esp_err_t remove_image(httpd_req_t *request)
{
    if (!may_access(request)) return denied(request);
    headers(request);
    if (request->content_len) return reply(request, "400 Bad Request", "请求格式错误。");
    uint32_t id;
    int fallback;
    if (!request_id(request, &id, &fallback)) return denied(request);
    portENTER_CRITICAL(&standby_lock);
    const AlbumWebStatus status_before_delete = standby_status;
    const bool setting = pending_selection.ticket != 0;
    portEXIT_CRITICAL(&standby_lock);
    if (setting || (!status_before_delete.rotate && status_before_delete.fixed_id == id &&
                    fallback != (int)status_before_delete.fallback)) {
        return reply(request, "409 Conflict", "固定待机图设置已更新，请刷新后重新确认删除。");
    }
    if (sd_card_acquire() != ESP_OK) return reply(request, "503 Service Unavailable", "无法读取 microSD 卡。");
    char path[ALBUM_PATH_BYTES];
    album_path(path, id, "jca");
    const int status = unlink(path);
    const int reason = errno;
    sd_card_release();
    if (status) {
        if (reason == ENOENT) return denied(request);
        return reply(request, "500 Internal Server Error", "删除失败，请检查 microSD 卡。");
    }
    album_rescan();
    return httpd_resp_sendstr(request, "OK");
}

static esp_err_t get_standby(httpd_req_t *request)
{
    if (!may_access(request)) return denied(request);
    headers(request);
    portENTER_CRITICAL(&standby_lock);
    const AlbumWebStatus status = standby_status;
    portEXIT_CRITICAL(&standby_lock);
    char body[192];
    snprintf(body, sizeof(body),
             "{\"mode\":\"%s\",\"fixed\":\"%08" PRIX32 "\",\"fallback\":%u,\"fallbackName\":\"%s\","
             "\"ticket\":%" PRIu32 ",\"saved\":%s}",
             !status.standby_photo ? "clock" : status.rotate ? "rotate" : "fixed",
             status.rotate ? 0 : status.fixed_id, status.fallback, ui_photos[status.fallback],
             status.ticket, status.saved ? "true" : "false");
    httpd_resp_set_type(request, "application/json; charset=utf-8");
    return httpd_resp_sendstr(request, body);
}

static esp_err_t set_standby(httpd_req_t *request)
{
    if (!may_access(request)) return denied(request);
    headers(request);
    if (request->content_len) return reply(request, "400 Bad Request", "请求格式错误。");
    uint32_t id;
    if (!request_id(request, &id, NULL)) return reply(request, "400 Bad Request", "照片编号无效。");
    if (sd_card_acquire() != ESP_OK) return reply(request, "503 Service Unavailable", "无法读取 microSD 卡。");
    char path[ALBUM_PATH_BYTES];
    album_path(path, id, "jca");
    FILE *file = fopen(path, "rb");
    AlbumImage image;
    const bool exists = file && album_read_image(file, &image);
    if (file) fclose(file);
    sd_card_release();
    if (!exists) return reply(request, "409 Conflict", "照片不可用，请刷新相册。");

    uint32_t ticket = 0;
    portENTER_CRITICAL(&standby_lock);
    if (!pending_selection.ticket) {
        if (++next_ticket == 0) ++next_ticket;
        ticket = next_ticket;
        pending_selection = (AlbumWebSelection){.photo_id = id, .ticket = ticket};
    }
    portEXIT_CRITICAL(&standby_lock);
    if (!ticket) return reply(request, "409 Conflict", "正在保存待机图，请稍后重试。");
    char body[16];
    snprintf(body, sizeof(body), "%" PRIu32, ticket);
    return reply(request, "202 Accepted", body);
}

static bool receive(httpd_req_t *request, char *data, size_t size)
{
    while (size) {
        const int count = httpd_req_recv(request, data, size);
        if (count <= 0) return false;
        data += count;
        size -= count;
    }
    return true;
}

static esp_err_t store_image(httpd_req_t *request)
{
    AlbumCatalog catalog;
    if (!album_scan(&catalog)) return reply(request, "500 Internal Server Error", "无法读取相册目录。");
    if (catalog.count >= ALBUM_LIMIT) return reply(request, "409 Conflict", "相册已满，请先删除一张照片。");
    if (mkdir(ALBUM_DIRECTORY, 0775) && errno != EEXIST) {
        return reply(request, "500 Internal Server Error", "无法创建相册目录。");
    }

    uint8_t header[ALBUM_HEADER_BYTES];
    AlbumImage image;
    if (!receive(request, (char *)header, sizeof(header))) return ESP_FAIL;
    if (!album_read_header(header, request->content_len, &image)) {
        return reply(request, "400 Bad Request", "图片格式或大小无效。");
    }

    struct stat info;
    char path[ALBUM_PATH_BYTES];
    const char temporary[] = ALBUM_DIRECTORY "/UPLOAD.TMP";
    uint32_t id;
    do {
        id = esp_random();
        album_path(path, id, "jca");
    } while (!id || stat(path, &info) == 0);

    char *buffer = malloc(BUFFER_BYTES);
    if (!buffer) return reply(request, "503 Service Unavailable", "设备内存不足，请稍后重试。");
    FILE *file = fopen(temporary, "wb+");
    bool written = file && fwrite(header, 1, sizeof(header), file) == sizeof(header);
    bool received = true;
    for (size_t remaining = request->content_len - sizeof(header); remaining && written;) {
        const size_t count = remaining < BUFFER_BYTES ? remaining : BUFFER_BYTES;
        received = receive(request, buffer, count);
        written = received && fwrite(buffer, 1, count, file) == count;
        remaining -= count;
    }
    free(buffer);

    const bool flushed = written && fflush(file) == 0;
    const bool valid = flushed && album_read_image(file, &image);
    const bool synced = valid && fsync(fileno(file)) == 0;
    const bool opened = file != NULL;
    const bool closed = opened && fclose(file) == 0;
    if (!synced || !closed || rename(temporary, path)) {
        if (opened) unlink(temporary);
        if (!received) return ESP_FAIL;
        if (flushed && !valid) return reply(request, "400 Bad Request", "图片格式或文件名无效。");
        return reply(request, "507 Insufficient Storage", "保存失败，请检查 microSD 卡和剩余空间。");
    }
    album_rescan();
    char saved_id[9];
    snprintf(saved_id, sizeof(saved_id), "%08" PRIX32, id);
    httpd_resp_set_type(request, "text/plain");
    return httpd_resp_sendstr(request, saved_id);
}

static esp_err_t upload(httpd_req_t *request)
{
    if (!may_access(request)) return denied(request);
    headers(request);
    char type[32];
    if (httpd_req_get_hdr_value_str(request, "Content-Type", type, sizeof(type)) != ESP_OK ||
        strcmp(type, "application/octet-stream")) {
        return reply(request, "415 Unsupported Media Type", "请通过相册页面上传图片。");
    }
    if (request->content_len < ALBUM_HEADER_BYTES || request->content_len > ALBUM_UPLOAD_LIMIT) {
        return reply(request, "413 Content Too Large", "图片超出相册大小限制。");
    }
    if (sd_card_acquire() != ESP_OK) return reply(request, "503 Service Unavailable", "无法读取 microSD 卡。");
    const esp_err_t result = store_image(request);
    sd_card_release();
    return result;
}

esp_err_t album_web_register(httpd_handle_t server, bool (*authorized)(httpd_req_t *))
{
    may_access = authorized;
    const httpd_uri_t routes[] = {
        {.uri = "/album", .method = HTTP_GET, .handler = page},
        {.uri = "/album.js", .method = HTTP_GET, .handler = script},
        {.uri = "/gifuct.js", .method = HTTP_GET, .handler = script},
        {.uri = "/album/list", .method = HTTP_GET, .handler = list},
        {.uri = "/album/standby", .method = HTTP_GET, .handler = get_standby},
        {.uri = "/album/standby", .method = HTTP_POST, .handler = set_standby},
        {.uri = "/album/item", .method = HTTP_GET, .handler = preview},
        {.uri = "/album/item", .method = HTTP_POST, .handler = remove_image},
        {.uri = "/album", .method = HTTP_POST, .handler = upload},
    };
    for (unsigned i = 0; i < sizeof(routes) / sizeof(routes[0]); ++i) {
        const esp_err_t result = httpd_register_uri_handler(server, &routes[i]);
        if (result != ESP_OK) return result;
    }
    return ESP_OK;
}
