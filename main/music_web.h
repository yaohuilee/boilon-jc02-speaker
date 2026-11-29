#pragma once

#include <stdbool.h>

#include "esp_http_server.h"

esp_err_t music_web_register(httpd_handle_t server, bool (*authorized)(httpd_req_t *));
