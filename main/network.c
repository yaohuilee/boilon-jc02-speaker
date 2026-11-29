#include "network.h"
#include "album_web.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "alarm_store.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_random.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "lwip/sockets.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "vendor/qrcodegen.h"

enum { WEB_PORT = 8080, MAX_QR_VERSION = 3, MAX_QR_SIZE = 29 };
typedef struct { char ssid[33], password[65]; } NetworkCredentials;

static const char *const TAG = "jc02-network";
static QueueHandle_t submissions;
static esp_netif_t *station;
static esp_netif_t *access_point;
static httpd_handle_t server;
static UiScreen service;
static bool configured, ap_on, trying, sntp_started;
static uint64_t station_retry_at, service_retry_at;
static NetworkCredentials saved, pending;
static char hotspot[24], hotspot_password[13], web_url[40];
static uint8_t qr_modules[MAX_QR_SIZE * MAX_QR_SIZE];
static int qr_size;
static atomic_uint_least32_t pin;
static atomic_uint_least32_t local_address;
static atomic_uint_least32_t station_leases;
static atomic_bool station_has_lease;
static atomic_bool time_sync_pending;
static uint32_t trial_lease;
static unsigned attempts, last_pin;
static char web_session[33];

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

static void time_synchronized(struct timeval *time_value)
{
    atomic_store(&time_sync_pending, true);
}

static void report_time_sync(void)
{
    if (!atomic_exchange(&time_sync_pending, false)) return;

    time_t utc = time(NULL);
    struct tm calendar;
    char stamp[21];
    if (!gmtime_r(&utc, &calendar) || !strftime(stamp, sizeof(stamp), "%Y-%m-%dT%H:%M:%SZ", &calendar)) return;

    unsigned primary = 0, fallback = 0;
    esp_netif_sntp_reachability(0, &primary);
    esp_netif_sntp_reachability(1, &fallback);
    ESP_LOGI(TAG, "SNTP synchronized: %s, reachability primary=0x%02x fallback=0x%02x", stamp, primary, fallback);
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

static const char wifi_form[] =
    "<!doctype html><meta name=viewport content='width=device-width, initial-scale=1'>"
    "<h1>BOILON JC-02 配网</h1><form method=post action='/'>"
    "<p><label>Wi-Fi 名称 <input name=ssid maxlength=32 required></label>"
    "<p><label>Wi-Fi 密码 <input type=password name=password maxlength=64></label>"
    "<p><button>连接</button></form>";
static const char web_form[] =
    "<!doctype html><meta name=viewport content='width=device-width, initial-scale=1'>"
    "<h1>BOILON JC-02 Web 配置</h1><form method=post action='/'>"
    "<p><label>六位登录码 <input name=code inputmode=numeric pattern='[0-9]{6}' maxlength=6 required></label>"
    "<p><button>登录</button></form>";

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

static void escape_name(char *out, const char *name)
{
    while (*name) {
        const char *entity = NULL;
        switch (*name) {
        case '&': entity = "&amp;"; break;
        case '<': entity = "&lt;"; break;
        case '>': entity = "&gt;"; break;
        case '"': entity = "&quot;"; break;
        case '\'': entity = "&#39;"; break;
        }
        if (entity) {
            strcpy(out, entity);
            out += strlen(entity);
        } else *out++ = *name;
        ++name;
    }
    *out = 0;
}

static const char *const day_keys[] = {"mo", "tu", "we", "th", "fr", "sa", "su"};
static const char *const day_labels[] = {"一", "二", "三", "四", "五", "六", "日"};

static esp_err_t day_fields(httpd_req_t *request, unsigned days)
{
    char field[128];
    for (unsigned day = 0; day < 7; ++day) {
        snprintf(field, sizeof(field), "<label><input type=checkbox name=%s value=1%s>周%s</label> ",
                 day_keys[day], days & (1u << day) ? " checked" : "", day_labels[day]);
        if (httpd_resp_sendstr_chunk(request, field) != ESP_OK) return ESP_FAIL;
    }
    return ESP_OK;
}

static esp_err_t rule_buttons(httpd_req_t *request, bool exists)
{
    return httpd_resp_sendstr_chunk(request, exists
        ? "</fieldset><button name=action value=save>保存</button> "
          "<button name=action value=delete formnovalidate>删除</button></form>"
        : "</fieldset><button name=action value=save>添加</button></form>");
}

static esp_err_t alarm_form(httpd_req_t *request, const Alarm *alarm, unsigned slot, unsigned revision)
{
    char name[(ALARM_NAME_BYTES - 1) * 6 + 1];
    char chunk[900], date[11];
    const bool exists = alarm_exists(alarm);
    escape_name(name, alarm->name);
    alarm_date_format(alarm->date, date);
    snprintf(chunk, sizeof(chunk),
             "<form method=post action='/'><input type=hidden name=slot value=%u>"
             "<input type=hidden name=rev value=%u><h2>%s</h2>"
             "<label>名称 <input name=name value=\"%s\" maxlength=32 required></label> "
             "<label>响铃时间 <input type=time name=time value='%02u:%02u' required></label> "
             "<label><input type=checkbox name=enabled value=1%s>启用</label>"
             "<p><label>一次性日期 <input type=date name=date value='%s' min='2023-01-01' max='2099-12-31'></label></p>"
             "<fieldset><legend>未指定日期时按星期重复</legend>",
             slot, revision, exists ? "编辑闹钟" : "新增闹钟", name,
             exists ? alarm->hour : 7u, exists ? alarm->minute : 30u,
             !exists || alarm->enabled ? " checked" : "", date);
    if (httpd_resp_sendstr_chunk(request, chunk) != ESP_OK ||
        day_fields(request, !exists || alarm->date ? ALARM_DAILY : alarm->days) != ESP_OK) return ESP_FAIL;
    return rule_buttons(request, exists);
}

static esp_err_t prompt_form(httpd_req_t *request, const Prompt *prompt, unsigned slot, unsigned revision)
{
    const bool exists = prompt->days != 0;
    const unsigned start = exists ? prompt->start : 9 * 60;
    char chunk[560];
    snprintf(chunk, sizeof(chunk),
             "<form method=post action='/'><input type=hidden name=kind value=prompt>"
             "<input type=hidden name=slot value=%u><input type=hidden name=rev value=%u><h3>%s</h3>"
             "<label>提示文字 <textarea name=name rows=3 maxlength=96 required dir=auto>",
             slot, revision, exists ? "编辑提示" : "新增提示");
    if (httpd_resp_sendstr_chunk(request, chunk) != ESP_OK) return ESP_FAIL;
    char escaped[(PROMPT_TEXT_BYTES - 1) * 6 + 1];
    escape_name(escaped, prompt->text);
    if (*escaped && httpd_resp_sendstr_chunk(request, escaped) != ESP_OK) return ESP_FAIL;
    snprintf(chunk, sizeof(chunk),
             "</textarea></label><p><label>开始 <input type=time name=time value='%02u:%02u' required></label> "
             "<label>结束 <input type=time name=end value='%02u:%02u'></label> "
             "<label>间隔（分钟） <input type=number name=interval min=0 max=1439 value=%u></label></p>"
             "<label><input type=checkbox name=enabled value=1%s>启用</label>"
             "<fieldset><legend>重复星期</legend>",
             start / 60, start % 60,
             prompt->interval ? (unsigned)prompt->end / 60 : 18u,
             prompt->interval ? (unsigned)prompt->end % 60 : 0u, (unsigned)prompt->interval,
             !exists || prompt->enabled ? " checked" : "");
    if (httpd_resp_sendstr_chunk(request, chunk) != ESP_OK ||
        day_fields(request, exists ? prompt->days : ALARM_DAILY) != ESP_OK) return ESP_FAIL;
    return rule_buttons(request, exists);
}

static esp_err_t show_rules(httpd_req_t *request)
{
    AlarmList list;
    const unsigned revision = alarm_store_read(&list, 0);
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Frame-Options", "DENY");
    httpd_resp_set_type(request, "text/html; charset=utf-8");
    if (httpd_resp_sendstr_chunk(request,
        "<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width, initial-scale=1'>"
        "<title>JC-02 定时提醒</title><style>body{max-width:42rem;margin:2rem auto;padding:0 1rem;"
        "font:1rem/1.5 system-ui}form{border:1px solid #adadad;border-radius:.6rem;padding:1rem;margin:1rem 0}"
        "fieldset{margin:.8rem 0}textarea{display:block;width:min(30rem,70vw)}"
        "button,input,textarea{font:inherit}button{padding:.2rem .8rem}label{display:inline-block}</style>"
        "<h1>JC-02 定时提醒</h1><nav><a href='#alarms'>闹钟</a> · <a href='#prompts'>语音提示</a> · <a href='/album'>相册</a></nav>"
        "<p>均按北京时间。请在音箱的「系统设置」打开对应总开关。</p>"
        "<h2 id=alarms>闹钟</h2><p>最多 8 组。名称最多 32 个 UTF-8 字节（约 10 个汉字）。"
        "填日期时只在当天响铃；日期留空时，请勾选至少一个星期。</p>") != ESP_OK) return ESP_FAIL;
    unsigned free_slot = ALARM_LIMIT;
    for (unsigned slot = 0; slot < ALARM_LIMIT; ++slot) {
        if (alarm_exists(&list.slots[slot])) {
            if (alarm_form(request, &list.slots[slot], slot, revision) != ESP_OK) return ESP_FAIL;
        } else if (free_slot == ALARM_LIMIT) free_slot = slot;
    }
    if (free_slot < ALARM_LIMIT && alarm_form(request, &list.slots[free_slot], free_slot, revision) != ESP_OK) {
        return ESP_FAIL;
    }
    if (httpd_resp_sendstr_chunk(request,
        "<h2 id=prompts>语音提示</h2><p>最多 8 组。文字最多 96 个 UTF-8 字节（约 32 个汉字）。"
        "间隔为 0 时只在开始时间播报；大于 0 时从开始播到结束。结束早于开始时跨午夜，星期按开始那天计算。</p>") != ESP_OK) {
        return ESP_FAIL;
    }
    PromptList prompts;
    const unsigned prompts_revision = prompt_store_read(&prompts, 0);
    free_slot = PROMPT_LIMIT;
    for (unsigned slot = 0; slot < PROMPT_LIMIT; ++slot) {
        if (prompts.slots[slot].days) {
            if (prompt_form(request, &prompts.slots[slot], slot, prompts_revision) != ESP_OK) return ESP_FAIL;
        } else if (free_slot == PROMPT_LIMIT) free_slot = slot;
    }
    if (free_slot < PROMPT_LIMIT && prompt_form(request, &prompts.slots[free_slot], free_slot, prompts_revision) != ESP_OK) {
        return ESP_FAIL;
    }
    return httpd_resp_sendstr_chunk(request, NULL);
}

static esp_err_t get_page(httpd_req_t *request)
{
    if (!is_local_endpoint(request)) return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, NULL);
    if (service == UI_WEB && web_signed_in(request)) return show_rules(request);
    return html(request, service == UI_WIFI ? wifi_form : web_form);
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
    return html(request, "<meta charset=utf-8><p>正在尝试连接。Wi-Fi 图标亮起后，按音箱上键返回。</p>"
                         "<a href='/'>重新输入</a>");
}

static esp_err_t submit_web(httpd_req_t *request, const char *body)
{
    const unsigned current = atomic_load(&pin);
    if (current != last_pin) { last_pin = current; attempts = 0; }
    if (!current || attempts >= 5) {
        httpd_resp_set_status(request, "429 Too Many Requests");
        return html(request, "<meta charset=utf-8><p>请等待屏幕上的下一组登录码。</p><a href='/'>返回</a>");
    }
    char expected[16];
    snprintf(expected, sizeof(expected), "code=%06u", current);
    if (strcmp(body, expected) || atomic_load(&pin) != current) {
        ++attempts;
        httpd_resp_set_status(request, "401 Unauthorized");
        return html(request, "<meta charset=utf-8><p>登录码有误或已更新。</p><a href='/'>返回</a>");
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
                if (!strcmp(field, day_keys[day])) days |= 1u << day;
            }
        }
    }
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
        return html(request, "<meta charset=utf-8><p>请检查日期、时间、星期和文字长度。语音提示请使用普通话文字或数字。</p>"
                             "<a href='/'>返回配置</a>");
    }
    const esp_err_t result = speech ? prompt_store_save(revision, slot, deleting ? NULL : &prompt)
                                    : alarm_store_save(revision, slot, deleting ? NULL : &alarm);
    if (result == ESP_ERR_INVALID_STATE) {
        httpd_resp_set_status(request, "409 Conflict");
        return html(request, "<meta charset=utf-8><p>配置已被修改，请刷新后重试。</p><a href='/'>返回配置</a>");
    }
    if (result != ESP_OK) {
        ESP_LOGW(TAG, "Could not save reminder rule: %s", esp_err_to_name(result));
        httpd_resp_set_status(request, "500 Internal Server Error");
        return html(request, "<meta charset=utf-8><p>配置保存失败。</p><a href='/'>返回配置</a>");
    }
    httpd_resp_set_hdr(request, "Location", speech ? "/#prompts" : "/#alarms");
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
    return html(request, "<meta charset=utf-8><p>请重新登录。</p><a href='/'>返回</a>");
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

static bool album_authorized(httpd_req_t *request)
{
    return service == UI_WEB && is_local_endpoint(request) && web_signed_in(request);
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
        config.stack_size = 8192;
        config.max_uri_handlers = 9;
    }
    service = screen;
    atomic_store(&local_address, address);
    const httpd_uri_t get = {.uri = "/", .method = HTTP_GET, .handler = get_page};
    const httpd_uri_t post = {.uri = "/", .method = HTTP_POST, .handler = post_page};
    if (httpd_start(&server, &config) != ESP_OK ||
        httpd_register_uri_handler(server, &get) != ESP_OK ||
        httpd_register_uri_handler(server, &post) != ESP_OK ||
        (screen == UI_WEB && album_web_register(server, album_authorized) != ESP_OK)) {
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
    if (connected && !sntp_started) {
        esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(
            2, ESP_SNTP_SERVER_LIST("ntp.aliyun.com", "ntp.tencent.com"));
        config.sync_cb = time_synchronized;
        config.wait_for_sync = false;
        sntp_started = esp_netif_sntp_init(&config) == ESP_OK;
        if (sntp_started) ESP_LOGI(TAG, "SNTP started: %s, fallback %s", config.servers[0], config.servers[1]);
    }
    report_time_sync();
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
    return !connected ? 0 : link.rssi >= -58 ? 3 : link.rssi >= -72 ? 2 : 1;
}
