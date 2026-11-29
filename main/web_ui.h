#pragma once

#include <stdbool.h>
#include "esp_http_server.h"

extern const char *const web_day_keys[7];

typedef enum { WEB_UI_LOGIN, WEB_UI_WIFI, WEB_UI_RULES, WEB_UI_ALBUM, WEB_UI_RADIO, WEB_UI_TIME } WebUiPage;

esp_err_t web_ui_start(httpd_req_t *request, WebUiPage page, const char *title);
esp_err_t web_ui_end(httpd_req_t *request);
esp_err_t web_ui_entry(httpd_req_t *request, bool provisioning, const char *error);
esp_err_t web_ui_notice(httpd_req_t *request, const char *title, const char *message, const char *back);
esp_err_t web_ui_rules(httpd_req_t *request);
esp_err_t web_ui_radio(httpd_req_t *request);
esp_err_t web_ui_time(httpd_req_t *request);
esp_err_t web_ui_asset(httpd_req_t *request);
