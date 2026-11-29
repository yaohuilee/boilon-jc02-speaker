#pragma once

#include <stdbool.h>
#include "esp_http_server.h"
#include "ui.h"

typedef struct {
    uint32_t photo_id, ticket;
} AlbumWebSelection;

AlbumWebSelection album_web_selection(void);
void album_web_publish(const Ui *ui, uint32_t completed, bool saved);

esp_err_t album_web_register(httpd_handle_t server, bool (*authorized)(httpd_req_t *));
