#include "network.h"
#include "album_web.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "alarm_store.h"
#include "esp_app_desc.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "music_web.h"
#include "radio.h"
#include "radio_store.h"
#include "time_sync.h"
#include "vendor/qrcodegen.h"
#include "web_ui.h"

enum { WEB_PORT = 8080, MAX_QR_VERSION = 3, MAX_QR_SIZE = 29 };
typedef struct { char ssid[33], password[65]; } NetworkCredentials;

static const char *const TAG = "jc02-network";
static QueueHandle_t submissions;
static esp_netif_t *station;
static esp_netif_t *access_point;
static httpd_handle_t server;
static UiScreen service;
static bool configured, ap_on, trying;
static uint64_t station_retry_at, service_retry_at;
static NetworkCredentials saved, pending;
static char hotspot[24], hotspot_password[13], web_url[40];
static uint8_t qr_modules[MAX_QR_SIZE * MAX_QR_SIZE];
static int qr_size;
static atomic_uint_least32_t pin;
static atomic_uint_least32_t local_address;
static atomic_uint_least32_t station_leases;
static atomic_bool station_has_lease;
static atomic_int battery_percent = -1;
static uint32_t trial_lease;
static unsigned attempts, last_pin;
static char web_session[33];
static portMUX_TYPE reminder_status_lock = portMUX_INITIALIZER_UNLOCKED;
static WebReminderStatus reminder_status;

void network_publish_reminders(const WebReminderStatus *status)
{
    portENTER_CRITICAL(&reminder_status_lock);
    reminder_status = *status;
    portEXIT_CRITICAL(&reminder_status_lock);
}

WebReminderStatus network_reminder_status(unsigned alarm_revision, unsigned prompt_revision)
{
    // A Web save can be followed by a GET before the app loop consumes the new revisions.
    for (unsigned waited = 0;; ++waited) {
        portENTER_CRITICAL(&reminder_status_lock);
        const WebReminderStatus status = reminder_status;
        portEXIT_CRITICAL(&reminder_status_lock);
        if ((status.alarm_revision == alarm_revision && status.prompt_revision == prompt_revision) ||
            waited == 4) return status;
        vTaskDelay(1);
    }
}

static void connect_station(const NetworkCredentials *credentials)
{
    atomic_store(&station_has_lease, false);
    esp_wifi_disconnect();
    wifi_config_t config = {0};
    memcpy(config.sta.ssid, credentials->ssid, strlen(credentials->ssid));
    memcpy(config.sta.password, credentials->password, strlen(credentials->password));
    if (esp_wifi_set_config(WIFI_IF_STA, &config) == ESP_OK && *credentials->ssid) {
        esp_wifi_connect();
    }
}

static void save_network(void)
{
    nvs_handle_t nvs;
    if (nvs_open("jc02_wifi", NVS_READWRITE, &nvs) != ESP_OK) return;
    if (nvs_set_blob(nvs, "station", &saved, sizeof(saved)) == ESP_OK) nvs_commit(nvs);
    nvs_close(nvs);
}

static void load_network(void)
{
    nvs_handle_t nvs;
    if (nvs_open("jc02_wifi", NVS_READONLY, &nvs) != ESP_OK) return;
    size_t size = sizeof(saved);
    if (nvs_get_blob(nvs, "station", &saved, &size) != ESP_OK || size != sizeof(saved)) saved = (NetworkCredentials){0};
    saved.ssid[sizeof(saved.ssid) - 1] = 0;
    saved.password[sizeof(saved.password) - 1] = 0;
    nvs_close(nvs);
}

static void load_previous_radio_network(void)
{
    // Earlier bench firmware stored its station in a separate partition at this address.
    if (*saved.ssid || nvs_flash_init_partition("radio_wifi") != ESP_OK) return;
    nvs_handle_t nvs;
    if (nvs_open_from_partition("radio_wifi", "radio", NVS_READONLY, &nvs) != ESP_OK) return;
    NetworkCredentials previous = {0};
    size_t ssid_size = sizeof(previous.ssid);
    size_t password_size = sizeof(previous.password);
    if (nvs_get_str(nvs, "ssid", previous.ssid, &ssid_size) == ESP_OK &&
        nvs_get_str(nvs, "password", previous.password, &password_size) == ESP_OK) {
        saved = previous;
    }
    nvs_close(nvs);
}

static void got_station_lease(void *context, esp_event_base_t base, int32_t id, void *data)
{
    atomic_fetch_add(&station_leases, 1);
    atomic_store(&station_has_lease, true);
}

static void lost_station_lease(void *context, esp_event_base_t base, int32_t id, void *data)
{
    atomic_store(&station_has_lease, false);
}

esp_err_t network_init(void)
{
    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "network interface");
    ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), TAG, "event loop");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, got_station_lease, NULL),
                        TAG, "station lease handler");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_LOST_IP, lost_station_lease, NULL),
                        TAG, "station lost IP handler");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, lost_station_lease, NULL),
                        TAG, "station disconnect handler");
    station = esp_netif_create_default_wifi_sta();
    access_point = esp_netif_create_default_wifi_ap();
    submissions = xQueueCreate(1, sizeof(NetworkCredentials));
    ESP_RETURN_ON_FALSE(station && access_point && submissions, ESP_ERR_NO_MEM, TAG, "network allocation");
    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    config.nvs_enable = 0;
    ESP_RETURN_ON_ERROR(esp_wifi_init(&config), TAG, "Wi-Fi");
    ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), TAG, "Wi-Fi storage");
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "station mode");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "Wi-Fi start");
    load_network();
    load_previous_radio_network();
    ESP_ERROR_CHECK_WITHOUT_ABORT(time_sync_init());
    uint8_t mac[6];
    ESP_RETURN_ON_ERROR(esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP), TAG, "hotspot ID");
    snprintf(hotspot, sizeof(hotspot), "BOILON-JC02-%02X%02X", mac[4], mac[5]);
    configured = true;
    return ESP_OK;
}

static bool is_local_endpoint(httpd_req_t *request)
{
    union {
        struct sockaddr_storage storage;
        struct sockaddr_in ipv4;
#if CONFIG_LWIP_IPV6
        struct sockaddr_in6 ipv6;
#endif
    } address = {0};
    socklen_t size = sizeof(address);
    const uint32_t expected = atomic_load(&local_address);
    if (!expected || getsockname(httpd_req_to_sockfd(request), (struct sockaddr *)&address, &size) != 0) return false;
    uint32_t local = 0;
    if (address.storage.ss_family == AF_INET && size >= sizeof(address.ipv4)) {
        local = address.ipv4.sin_addr.s_addr;
    }
#if CONFIG_LWIP_IPV6
    else if (address.storage.ss_family == AF_INET6 && size >= sizeof(address.ipv6) &&
             IN6_IS_ADDR_V4MAPPED(&address.ipv6.sin6_addr)) {
        memcpy(&local, &address.ipv6.sin6_addr.s6_addr[12], sizeof(local));
    }
#endif
    if (local != expected) return false;

    char host[32], allowed[32];
    esp_ip4_addr_t ip = {.addr = expected};
    if (service == UI_WIFI) snprintf(allowed, sizeof(allowed), IPSTR, IP2STR(&ip));
    else snprintf(allowed, sizeof(allowed), IPSTR ":%d", IP2STR(&ip), WEB_PORT);
    if (httpd_req_get_hdr_value_str(request, "Host", host, sizeof(host)) != ESP_OK || strcmp(host, allowed)) return false;
    if (request->method == HTTP_POST && httpd_req_get_hdr_value_len(request, "Origin")) {
        char origin[40], allowed_origin[40];
        snprintf(allowed_origin, sizeof(allowed_origin), "http://%s", allowed);
        if (httpd_req_get_hdr_value_str(request, "Origin", origin, sizeof(origin)) != ESP_OK ||
            strcmp(origin, allowed_origin)) return false;
    }
    return true;
}

static esp_err_t html(httpd_req_t *request, const char *content)
{
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Frame-Options", "DENY");
    httpd_resp_set_type(request, "text/html; charset=utf-8");
    return httpd_resp_sendstr(request, content);
}

static bool web_signed_in(httpd_req_t *request)
{
    char cookies[256];
    if (!*web_session ||
        httpd_req_get_hdr_value_str(request, "Cookie", cookies, sizeof(cookies)) != ESP_OK) return false;
    char *remaining = NULL;
    for (char *cookie = strtok_r(cookies, ";", &remaining); cookie;
         cookie = strtok_r(NULL, ";", &remaining)) {
        while (*cookie == ' ') ++cookie;
        if (!strncmp(cookie, "jc02=", 5) && !strcmp(cookie + 5, web_session)) return true;
    }
    return false;
}

static esp_err_t get_page(httpd_req_t *request)
{
    if (!is_local_endpoint(request)) return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, NULL);
    if (service == UI_WEB && web_signed_in(request)) return web_ui_rules(request);
    return web_ui_entry(request, service == UI_WIFI, NULL);
}

static bool receive_form(httpd_req_t *request, char *body, size_t capacity)
{
    if (!request->content_len || request->content_len >= capacity) return false;
    size_t total = 0;
    while (total < request->content_len) {
        int length = httpd_req_recv(request, body + total, request->content_len - total);
        if (length <= 0) return false;
        total += length;
    }
    if (memchr(body, 0, total)) return false;
    body[total] = 0;
    return true;
}

static int hex(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool decode(const char *value, char *out, size_t capacity)
{
    size_t size = 0;
    while (*value) {
        unsigned char c = *value++;
        if (c == '+') c = ' ';
        else if (c == '%') {
            if (!value[0] || !value[1]) return false;
            int upper = hex(value[0]), lower = hex(value[1]);
            if (upper < 0 || lower < 0) return false;
            c = (unsigned char)(upper * 16 + lower);
            value += 2;
        }
        if (!c || size + 1 >= capacity) return false;
        out[size++] = (char)c;
    }
    out[size] = 0;
    return true;
}

static esp_err_t submit_wifi(httpd_req_t *request, char *body)
{
    NetworkCredentials credentials = {0};
    char *password = strstr(body, "&password=");
    if (strncmp(body, "ssid=", 5) || !password) return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, NULL);
    *password = 0;
    if (!decode(body + 5, credentials.ssid, sizeof(credentials.ssid)) || !*credentials.ssid ||
        !decode(password + 10, credentials.password, sizeof(credentials.password))) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid Wi-Fi name or password");
    }
    xQueueOverwrite(submissions, &credentials);
    return web_ui_notice(request, "正在尝试连接", "音箱的 Wi-Fi 图标亮起后，按机身上键返回。", "/");
}

static esp_err_t submit_web(httpd_req_t *request, const char *body)
{
    const unsigned current = atomic_load(&pin);
    if (current != last_pin) { last_pin = current; attempts = 0; }
    if (!current || attempts >= 5) {
        httpd_resp_set_status(request, "429 Too Many Requests");
        return web_ui_entry(request, false, "请等待屏幕上的下一组登录码。");
    }
    char expected[16];
    snprintf(expected, sizeof(expected), "code=%06u", current);
    if (strcmp(body, expected) || atomic_load(&pin) != current) {
        ++attempts;
        httpd_resp_set_status(request, "401 Unauthorized");
        return web_ui_entry(request, false, "登录码有误或已更新，请查看音箱屏幕。");
    }
    uint32_t token[4];
    esp_fill_random(token, sizeof(token));
    snprintf(web_session, sizeof(web_session), "%08x%08x%08x%08x",
             (unsigned)token[0], (unsigned)token[1], (unsigned)token[2], (unsigned)token[3]);
    char cookie[80];
    snprintf(cookie, sizeof(cookie), "jc02=%s; Path=/; HttpOnly; SameSite=Strict", web_session);
    httpd_resp_set_hdr(request, "Set-Cookie", cookie);
    httpd_resp_set_hdr(request, "Location", "/");
    httpd_resp_set_status(request, "303 See Other");
    return html(request, "");
}

static bool form_number(const char *value, unsigned *number)
{
    unsigned result = 0;
    if (!*value) return false;
    for (; *value; ++value) {
        if (*value < '0' || *value > '9' || result > (UINT32_MAX - (*value - '0')) / 10) return false;
        result = result * 10 + (*value - '0');
    }
    *number = result;
    return true;
}

static int form_time(const char *at)
{
    if (strlen(at) != 5 || at[2] != ':' || at[0] < '0' || at[0] > '9' || at[1] < '0' || at[1] > '9') return -1;
    const unsigned hour = (at[0] - '0') * 10 + at[1] - '0';
    unsigned minute = 0;
    if (hour >= 24 || !form_number(at + 3, &minute) || minute >= 60) return -1;
    return (int)(hour * 60 + minute);
}

static esp_err_t submit_rule(httpd_req_t *request, char *body)
{
    unsigned slot = UINT32_MAX, revision = 0, interval = 0;
    char action[8] = "", at[6] = "", until[6] = "", date[11] = "", name[PROMPT_TEXT_BYTES] = "";
    bool valid = true, speech = false, enabled = false;
    uint8_t days = 0;
    char *rest = NULL;
    for (char *field = strtok_r(body, "&", &rest); field; field = strtok_r(NULL, "&", &rest)) {
        char *value = strchr(field, '=');
        if (!value) continue;
        *value++ = 0;
        if (!strcmp(field, "slot")) {
            valid &= form_number(value, &slot);
        } else if (!strcmp(field, "rev")) {
            valid &= form_number(value, &revision);
        } else if (!strcmp(field, "action")) {
            valid &= decode(value, action, sizeof(action));
        } else if (!strcmp(field, "name")) valid &= decode(value, name, sizeof(name));
        else if (!strcmp(field, "time")) valid &= decode(value, at, sizeof(at));
        else if (!strcmp(field, "end")) valid &= decode(value, until, sizeof(until));
        else if (!strcmp(field, "date")) valid &= decode(value, date, sizeof(date));
        else if (!strcmp(field, "interval")) valid &= !*value || form_number(value, &interval);
        else if (!strcmp(field, "enabled")) enabled = !strcmp(value, "1");
        else if (!strcmp(field, "kind")) speech = !strcmp(value, "prompt");
        else if (!strcmp(value, "1")) {
            for (unsigned day = 0; day < 7; ++day) {
                if (!strcmp(field, web_day_keys[day])) days |= 1u << day;
            }
        }
    }
    const char *back = speech ? "/#prompts" : "/#alarms";
    const bool deleting = !strcmp(action, "delete");
    const int start = form_time(at), end = form_time(until);
    const uint16_t one_time = alarm_date_parse(date);
    Alarm alarm = {.hour = (uint8_t)(start / 60), .minute = (uint8_t)(start % 60),
                   .days = one_time ? 0 : days, .enabled = enabled, .date = one_time};
    Prompt prompt = {.start = (uint16_t)start, .end = interval ? (uint16_t)end : 0,
                     .interval = (uint16_t)interval, .days = days, .enabled = enabled};
    const size_t name_len = strlen(name);
    if (name_len < sizeof(alarm.name)) memcpy(alarm.name, name, name_len + 1);
    memcpy(prompt.text, name, name_len + 1);
    if (slot >= (speech ? PROMPT_LIMIT : ALARM_LIMIT) || !revision || (!deleting && (!valid ||
        strcmp(action, "save") || start < 0 || (speech
            ? interval >= 1440 || !prompt_valid(&prompt) : (*date && !one_time) || !alarm_valid(&alarm))))) {
        httpd_resp_set_status(request, "400 Bad Request");
        return web_ui_notice(request, "请检查填写内容",
                             "请检查日期、时间、星期和文字长度。语音提示请使用普通话文字或数字。", back);
    }
    const esp_err_t result = speech ? prompt_store_save(revision, slot, deleting ? NULL : &prompt)
                                    : alarm_store_save(revision, slot, deleting ? NULL : &alarm);
    if (result == ESP_ERR_INVALID_STATE) {
        httpd_resp_set_status(request, "409 Conflict");
        return web_ui_notice(request, "配置已更新", "请返回查看当前设置后重试。", back);
    }
    if (result != ESP_OK) {
        ESP_LOGW(TAG, "Could not save reminder rule: %s", esp_err_to_name(result));
        httpd_resp_set_status(request, "500 Internal Server Error");
        return web_ui_notice(request, "保存失败", "设备暂时无法保存这条提醒，请稍后重试。", back);
    }
    const char *location = deleting ? (speech ? "/?result=prompt-deleted#prompts" : "/?result=alarm-deleted#alarms")
                                    : (speech ? "/?result=prompt-saved#prompts" : "/?result=alarm-saved#alarms");
    httpd_resp_set_hdr(request, "Location", location);
    httpd_resp_set_status(request, "303 See Other");
    return html(request, "");
}

static esp_err_t post_page(httpd_req_t *request)
{
    if (!is_local_endpoint(request)) return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, NULL);
    char type[40];
    if (httpd_req_get_hdr_value_str(request, "Content-Type", type, sizeof(type)) != ESP_OK ||
        strcmp(type, "application/x-www-form-urlencoded")) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, NULL);
    }
    char body[512];
    if (!receive_form(request, body, sizeof(body))) return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, NULL);
    if (service == UI_WIFI) return submit_wifi(request, body);
    if (!strncmp(body, "code=", 5)) return submit_web(request, body);
    if (web_signed_in(request)) return submit_rule(request, body);
    httpd_resp_set_status(request, "401 Unauthorized");
    return web_ui_entry(request, false, "登录会话已结束，请重新登录。");
}

static void stop_server(void)
{
    atomic_store(&pin, 0);
    atomic_store(&local_address, 0);
    if (server) {
        httpd_stop(server);
        server = NULL;
    }
    web_session[0] = 0;
    last_pin = attempts = 0;
    service = UI_OFF;
    web_url[0] = 0;
    qr_size = 0;
}

static void stop_access_point(void)
{
    if (!ap_on) return;
    esp_wifi_set_mode(WIFI_MODE_STA);
    if (trying) {
        trying = false;
        connect_station(&saved);
    }
    pending = (NetworkCredentials){0};
    ap_on = false;
    xQueueReset(submissions);
}

void network_stop(void)
{
    stop_server();
    stop_access_point();
}

static bool config_authorized(httpd_req_t *request)
{
    return service == UI_WEB && is_local_endpoint(request) && web_signed_in(request);
}

static unsigned wifi_signal_bars(int rssi)
{
    return rssi >= -58 ? 3 : rssi >= -72 ? 2 : 1;
}

static esp_err_t get_device_page(httpd_req_t *request)
{
    if (!config_authorized(request)) return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, NULL);
    char ipv4[NETWORK_IPV4_TEXT_SIZE];
    WebDeviceStatus status = {
        .version = esp_app_get_description()->version,
        .ipv4 = network_station_ipv4(ipv4) ? ipv4 : NULL,
        .battery = atomic_load(&battery_percent),
        .uptime_seconds = esp_timer_get_time() / 1000000,
    };
    wifi_ap_record_t link;
    if (status.ipv4 && esp_wifi_sta_get_ap_info(&link) == ESP_OK) {
        status.rssi = link.rssi;
        status.bars = wifi_signal_bars(link.rssi);
    }
    return web_ui_device(request, &status);
}

static esp_err_t get_radio_page(httpd_req_t *request)
{
    if (!config_authorized(request)) return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, NULL);
    return web_ui_radio(request);
}

static esp_err_t radio_notice(httpd_req_t *request, const char *status, const char *title, const char *message)
{
    httpd_resp_set_status(request, status);
    return web_ui_notice(request, title, message, "/radio");
}

static esp_err_t check_radio_source(httpd_req_t *request, const char *url)
{
    httpd_resp_set_type(request, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    if (!radio_url_valid(url)) {
        httpd_resp_set_status(request, "400 Bad Request");
        return httpd_resp_sendstr(request, "请输入完整的 HTTP 或 HTTPS 电台地址。");
    }
    const RadioProbe result = radio_probe(url);
    if (result == RADIO_PROBE_OK) return httpd_resp_sendstr(request, "直播列表与 TS 分片可读取。");
    httpd_resp_set_status(request, result == RADIO_PROBE_UNSUPPORTED ? "415 Unsupported Media Type" : "502 Bad Gateway");
    return httpd_resp_sendstr(request, result == RADIO_PROBE_UNSUPPORTED
        ? "地址能访问，但未读到受支持的 HLS 直播媒体列表或 MPEG-TS 分片。"
        : "音箱无法连接或完整读取电台源，请检查地址和网络。");
}

static esp_err_t post_radio_page(httpd_req_t *request)
{
    if (!config_authorized(request)) return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, NULL);
    char type[40], body[1024];
    if (httpd_req_get_hdr_value_str(request, "Content-Type", type, sizeof(type)) != ESP_OK ||
        strcmp(type, "application/x-www-form-urlencoded") || !receive_form(request, body, sizeof(body))) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, NULL);
    }

    unsigned slot = UINT32_MAX, revision = 0;
    char action[12] = "";
    RadioStation station = {0};
    bool form_valid = true, fields_valid = true;
    char *rest = NULL;
    for (char *field = strtok_r(body, "&", &rest); field; field = strtok_r(NULL, "&", &rest)) {
        char *value = strchr(field, '=');
        if (!value) continue;
        *value++ = 0;
        if (!strcmp(field, "slot")) form_valid &= form_number(value, &slot);
        else if (!strcmp(field, "rev")) form_valid &= form_number(value, &revision);
        else if (!strcmp(field, "action")) form_valid &= decode(value, action, sizeof(action));
        else if (!strcmp(field, "name")) fields_valid &= decode(value, station.name, sizeof(station.name));
        else if (!strcmp(field, "url")) fields_valid &= decode(value, station.url, sizeof(station.url));
    }
    if (form_valid && !strcmp(action, "probe")) return check_radio_source(request, fields_valid ? station.url : "");

    RadioCatalog catalog;
    const unsigned current = radio_store_read(&catalog, 0);
    if (!form_valid || !revision) return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, NULL);
    if (current != revision) return radio_notice(request, "409 Conflict", "电台列表已更新", "请返回列表后重试。");

    const char *location = "/radio?result=saved";
    if (!strcmp(action, "restore")) {
        catalog = radio_defaults;
        location = "/radio?result=restored";
    } else if (!strcmp(action, "save") && slot <= catalog.count && slot < RADIO_STATION_LIMIT &&
               fields_valid && radio_station_valid(&station)) {
        if (slot < catalog.count) {
            station.id = catalog.stations[slot].id;
        } else {
            bool collision;
            do {
                station.id = esp_random();
                collision = station.id <= radio_defaults.count;
                for (unsigned i = 0; i < catalog.count && !collision; ++i) {
                    collision = catalog.stations[i].id == station.id;
                }
            } while (collision);
            ++catalog.count;
        }
        catalog.stations[slot] = station;
    } else if (!strcmp(action, "delete") && slot < catalog.count) {
        --catalog.count;
        memmove(&catalog.stations[slot], &catalog.stations[slot + 1],
                (catalog.count - slot) * sizeof(station));
        catalog.stations[catalog.count] = (RadioStation){0};
        location = "/radio?result=deleted";
    } else if ((!strcmp(action, "up") && slot > 0 && slot < catalog.count) ||
               (!strcmp(action, "down") && slot < catalog.count && slot + 1 < catalog.count)) {
        const unsigned other = action[0] == 'u' ? slot - 1 : slot + 1;
        station = catalog.stations[other];
        catalog.stations[other] = catalog.stations[slot];
        catalog.stations[slot] = station;
        location = "/radio?result=moved";
    } else {
        return radio_notice(request, "400 Bad Request", "无法保存电台",
                            "请检查电台名称、HTTP(S) 地址和列表容量。");
    }
    const esp_err_t result = radio_store_save(&catalog, revision);
    if (result == ESP_ERR_INVALID_STATE) return radio_notice(request, "409 Conflict", "电台列表已更新", "请返回列表后重试。");
    if (result != ESP_OK) return radio_notice(request, "500 Internal Server Error", "保存失败", "设备暂时无法保存电台列表。");
    httpd_resp_set_hdr(request, "Location", location);
    httpd_resp_set_status(request, "303 See Other");
    return html(request, "");
}

static esp_err_t get_time_page(httpd_req_t *request)
{
    if (!config_authorized(request)) return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, NULL);
    return web_ui_time(request);
}

static esp_err_t test_time_server(httpd_req_t *request, const char *server_name)
{
    httpd_resp_set_type(request, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    if (!time_server_valid(server_name)) {
        httpd_resp_set_status(request, "400 Bad Request");
        return httpd_resp_sendstr(request, "请输入服务器域名或 IPv4 地址。");
    }
    unsigned milliseconds;
    char message[96];
    switch (time_sync_probe(server_name, &milliseconds)) {
    case TIME_PROBE_OK:
        snprintf(message, sizeof(message), "收到有效 NTP 响应，往返约 %u ms。", milliseconds);
        return httpd_resp_sendstr(request, message);
    case TIME_PROBE_LOOKUP:
        httpd_resp_set_status(request, "502 Bad Gateway");
        return httpd_resp_sendstr(request, "无法解析服务器地址。");
    case TIME_PROBE_TIMEOUT:
        httpd_resp_set_status(request, "504 Gateway Timeout");
        return httpd_resp_sendstr(request, "未收到 NTP 响应，请检查网络或服务器的 UDP 123 端口。");
    case TIME_PROBE_REPLY:
        httpd_resp_set_status(request, "502 Bad Gateway");
        return httpd_resp_sendstr(request, "服务器返回的 NTP 响应无效或尚未同步。");
    default:
        httpd_resp_set_status(request, "502 Bad Gateway");
        return httpd_resp_sendstr(request, "无法向 NTP 服务器发送请求。");
    }
}

static esp_err_t post_time_page(httpd_req_t *request)
{
    if (!config_authorized(request)) return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, NULL);
    char type[40], body[512];
    if (httpd_req_get_hdr_value_str(request, "Content-Type", type, sizeof(type)) != ESP_OK ||
        strcmp(type, "application/x-www-form-urlencoded") || !receive_form(request, body, sizeof(body))) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, NULL);
    }

    TimeServers servers = {0};
    char action[12] = "", probe[TIME_SERVER_BYTES] = "";
    unsigned revision = 0;
    bool valid = true;
    char *rest = NULL;
    for (char *field = strtok_r(body, "&", &rest); field; field = strtok_r(NULL, "&", &rest)) {
        char *value = strchr(field, '=');
        if (!value) continue;
        *value++ = 0;
        if (!strcmp(field, "action")) valid &= decode(value, action, sizeof(action));
        else if (!strcmp(field, "rev")) valid &= form_number(value, &revision);
        else if (!strcmp(field, "primary")) valid &= decode(value, servers.primary, sizeof(servers.primary));
        else if (!strcmp(field, "backup")) valid &= decode(value, servers.backup, sizeof(servers.backup));
        else if (!strcmp(field, "server")) valid &= decode(value, probe, sizeof(probe));
    }
    if (!strcmp(action, "probe")) return test_time_server(request, valid ? probe : "");
    const TimeSyncStatus status = time_sync_status();
    if (valid && !strcmp(action, "swap")) {
        memcpy(servers.primary, status.servers.backup, sizeof(servers.primary));
        memcpy(servers.backup, status.servers.primary, sizeof(servers.backup));
    } else if (!valid || strcmp(action, "save")) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, NULL);
    }

    const esp_err_t result = time_sync_save(&servers, revision);
    if (result == ESP_ERR_INVALID_ARG) {
        httpd_resp_set_status(request, "400 Bad Request");
        return web_ui_notice(request, "地址无效", "请输入两个不同的域名或 IPv4 地址。", "/time");
    }
    if (result == ESP_ERR_INVALID_STATE) {
        httpd_resp_set_status(request, "409 Conflict");
        return web_ui_notice(request, "对时配置已更新", "请返回查看当前设置后重试。", "/time");
    }
    if (result != ESP_OK) {
        httpd_resp_set_status(request, "500 Internal Server Error");
        return web_ui_notice(request, "保存失败", "设备暂时无法保存对时设置。", "/time");
    }
    httpd_resp_set_hdr(request, "Location", "/time?result=saved");
    httpd_resp_set_status(request, "303 See Other");
    return html(request, "");
}

static esp_err_t get_web_asset(httpd_req_t *request)
{
    if (!is_local_endpoint(request)) return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, NULL);
    return web_ui_asset(request);
}

static bool start_server(UiScreen screen, int port, uint32_t address)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = port;
    config.recv_wait_timeout = 2;
    config.send_wait_timeout = 2;
    config.max_open_sockets = 3;
    config.lru_purge_enable = true;
    if (screen == UI_WEB) {
        config.stack_size = 10240;
        config.max_uri_handlers = 23;
        config.max_open_sockets = 5;
    }
    service = screen;
    atomic_store(&local_address, address);
    const httpd_uri_t get = {.uri = "/", .method = HTTP_GET, .handler = get_page};
    const httpd_uri_t post = {.uri = "/", .method = HTTP_POST, .handler = post_page};
    const httpd_uri_t css = {.uri = "/config.css", .method = HTTP_GET, .handler = get_web_asset};
    const httpd_uri_t js = {.uri = "/config.js", .method = HTTP_GET, .handler = get_web_asset};
    const httpd_uri_t radio_get = {.uri = "/radio", .method = HTTP_GET, .handler = get_radio_page};
    const httpd_uri_t radio_post = {.uri = "/radio", .method = HTTP_POST, .handler = post_radio_page};
    const httpd_uri_t time_get = {.uri = "/time", .method = HTTP_GET, .handler = get_time_page};
    const httpd_uri_t time_post = {.uri = "/time", .method = HTTP_POST, .handler = post_time_page};
    const httpd_uri_t device_get = {.uri = "/device", .method = HTTP_GET, .handler = get_device_page};
    if (httpd_start(&server, &config) != ESP_OK ||
        httpd_register_uri_handler(server, &get) != ESP_OK ||
        httpd_register_uri_handler(server, &post) != ESP_OK ||
        httpd_register_uri_handler(server, &css) != ESP_OK ||
        httpd_register_uri_handler(server, &js) != ESP_OK ||
        (screen == UI_WEB && (album_web_register(server, config_authorized) != ESP_OK ||
                              music_web_register(server, config_authorized) != ESP_OK ||
                              httpd_register_uri_handler(server, &radio_get) != ESP_OK ||
                              httpd_register_uri_handler(server, &radio_post) != ESP_OK ||
                              httpd_register_uri_handler(server, &time_get) != ESP_OK ||
                              httpd_register_uri_handler(server, &time_post) != ESP_OK ||
                              httpd_register_uri_handler(server, &device_get) != ESP_OK))) {
        stop_server();
        return false;
    }
    return true;
}

static void encode_qr(const char *url)
{
    uint8_t work[qrcodegen_BUFFER_LEN_FOR_VERSION(MAX_QR_VERSION)];
    uint8_t result[qrcodegen_BUFFER_LEN_FOR_VERSION(MAX_QR_VERSION)];
    qr_size = 0;
    if (!qrcodegen_encodeText(url, work, result, qrcodegen_Ecc_LOW, 1, MAX_QR_VERSION, qrcodegen_Mask_AUTO, true)) return;
    qr_size = qrcodegen_getSize(result);
    for (int y = 0; y < qr_size; ++y) {
        for (int x = 0; x < qr_size; ++x) qr_modules[y * qr_size + x] = qrcodegen_getModule(result, x, y);
    }
}

static void start_access_point(void)
{
    if (ap_on || esp_wifi_set_mode(WIFI_MODE_APSTA) != ESP_OK) return;
    uint8_t random[6];
    esp_fill_random(random, sizeof(random));
    snprintf(hotspot_password, sizeof(hotspot_password), "%02X%02X%02X%02X%02X%02X",
             random[0], random[1], random[2], random[3], random[4], random[5]);
    wifi_config_t config = {.ap = {.channel = 1, .authmode = WIFI_AUTH_WPA2_PSK, .max_connection = 2}};
    memcpy(config.ap.ssid, hotspot, strlen(hotspot));
    memcpy(config.ap.password, hotspot_password, strlen(hotspot_password));
    esp_netif_ip_info_t info;
    if (esp_wifi_set_config(WIFI_IF_AP, &config) != ESP_OK ||
        esp_netif_get_ip_info(access_point, &info) != ESP_OK ||
        !start_server(UI_WIFI, 80, info.ip.addr)) {
        esp_wifi_set_mode(WIFI_MODE_STA);
        return;
    }
    ap_on = true;
    encode_qr("http://192.168.4.1");
}

static void start_web(uint32_t ip)
{
    if (!start_server(UI_WEB, WEB_PORT, ip)) return;
    const esp_ip4_addr_t address = {.addr = ip};
    snprintf(web_url, sizeof(web_url), "http://" IPSTR ":%d", IP2STR(&address), WEB_PORT);
    encode_qr(web_url);
    last_pin = 0;
}

bool network_station_ipv4(char address[NETWORK_IPV4_TEXT_SIZE])
{
    esp_netif_ip_info_t info;
    if (!station || !atomic_load(&station_has_lease) ||
        esp_netif_get_ip_info(station, &info) != ESP_OK || !info.ip.addr) return false;
    snprintf(address, NETWORK_IPV4_TEXT_SIZE, IPSTR, IP2STR(&info.ip));
    return true;
}

unsigned network_update(const Ui *ui, UiDisplayData *display)
{
    atomic_store(&battery_percent, display->battery);
    display->hotspot = display->hotspot_password = display->web_url = NULL;
    display->qr_modules = NULL;
    if (!configured) return 0;
    if (service != UI_OFF && ui->screen != service) network_stop();
    static UiScreen last_screen;
    if (ui->screen != last_screen) service_retry_at = 0;
    last_screen = ui->screen;
    if (ui->screen == UI_WIFI && service == UI_OFF && ui->now >= service_retry_at) {
        start_access_point();
        service_retry_at = ui->now + 1500;
    }
    if (ui->screen == UI_WIFI && ap_on) {
        display->hotspot = hotspot;
        display->hotspot_password = hotspot_password;
        if (xQueueReceive(submissions, &pending, 0) == pdTRUE) {
            trying = true;
            trial_lease = atomic_load(&station_leases);
            connect_station(&pending);
            station_retry_at = ui->now + 10000;
        }
    }

    wifi_ap_record_t link;
    esp_netif_ip_info_t info;
    bool connected = atomic_load(&station_has_lease) &&
                     esp_netif_get_ip_info(station, &info) == ESP_OK && info.ip.addr &&
                     esp_wifi_sta_get_ap_info(&link) == ESP_OK;
    if (trying && connected && atomic_load(&station_leases) != trial_lease &&
        !strcmp((const char *)link.ssid, pending.ssid)) {
        trying = false;
        saved = pending;
        pending = (NetworkCredentials){0};
        save_network();
    } else if (!connected && ui->now >= station_retry_at && *saved.ssid && !trying) {
        connect_station(&saved);
        station_retry_at = ui->now + 5000;
    }
    time_sync_update(connected, ui->now);
    if (ui->screen == UI_WEB) {
        if (service == UI_WEB && (!connected || atomic_load(&local_address) != info.ip.addr)) stop_server();
        if (connected && service == UI_OFF && ui->now >= service_retry_at) {
            start_web(info.ip.addr);
            service_retry_at = ui->now + 1500;
        }
        if (service == UI_WEB) {
            atomic_store(&pin, ui->web_code);
            display->web_url = web_url;
        }
    }
    if (service != UI_OFF && qr_size) {
        display->qr_modules = qr_modules;
        display->qr_size = qr_size;
    }
    return connected ? wifi_signal_bars(link.rssi) : 0;
}
