#include "web_ui.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "alarm_store.h"
#include "network.h"
#include "radio_store.h"
#include "time_sync.h"

extern const char css_start[] asm("_binary_config_css_start");
extern const char css_end[] asm("_binary_config_css_end");
extern const char js_start[] asm("_binary_config_js_start");
extern const char js_end[] asm("_binary_config_js_end");

#define BRAND "<div class=brand><span class=brand-mark aria-hidden=true></span><span><b>BOILON</b><small>JC-02</small></span></div>"

static esp_err_t chunk(httpd_req_t *request, const char *content)
{
    return httpd_resp_sendstr_chunk(request, content);
}

esp_err_t web_ui_start(httpd_req_t *request, WebUiPage page, const char *title)
{
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Frame-Options", "DENY");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_type(request, "text/html; charset=utf-8");
    if (chunk(request,
        "<!doctype html><html lang=zh-CN><head><meta charset=utf-8>"
        "<meta name=viewport content='width=device-width, initial-scale=1'>"
        "<link rel=icon href='data:,'><link rel=stylesheet href=/config.css><script src=/config.js defer></script>"
        "<title>JC-02 · ") != ESP_OK ||
        chunk(request, title) != ESP_OK || chunk(request, "</title></head>") != ESP_OK) return ESP_FAIL;
    if (page == WEB_UI_LOGIN || page == WEB_UI_WIFI) {
        return chunk(request, "<body class=entry><main class=entry-card>" BRAND);
    }

    if (chunk(request,
        "<body class=console><a class=skip href=#main>跳到主要内容</a>"
        "<aside class=sidebar>" BRAND "<nav aria-label='配置导航'>"
        "<a href='/#alarms' data-section=alarms><span class='nav-icon icon-alarm' aria-hidden=true></span>闹钟</a>"
        "<a href='/#prompts' data-section=prompts><span class='nav-icon icon-prompt' aria-hidden=true></span>语音提示</a>") != ESP_OK) return ESP_FAIL;
    if (chunk(request, page == WEB_UI_ALBUM
        ? "<a href=/album aria-current=page>"
        : "<a href=/album>") != ESP_OK) return ESP_FAIL;
    if (chunk(request, "<span class='nav-icon icon-photo' aria-hidden=true></span>相册</a>") != ESP_OK) return ESP_FAIL;
    if (chunk(request, page == WEB_UI_RADIO
        ? "<a href=/radio aria-current=page>"
        : "<a href=/radio>") != ESP_OK) return ESP_FAIL;
    if (chunk(request, "<span class='nav-icon icon-radio' aria-hidden=true></span>电台</a>") != ESP_OK) return ESP_FAIL;
    if (chunk(request, page == WEB_UI_MUSIC
        ? "<a href=/music aria-current=page>"
        : "<a href=/music>") != ESP_OK) return ESP_FAIL;
    if (chunk(request, "<span class='nav-icon icon-music' aria-hidden=true></span>本地音乐</a>") != ESP_OK) return ESP_FAIL;
    if (chunk(request, page == WEB_UI_TIME
        ? "<a href=/time aria-current=page>"
        : "<a href=/time>") != ESP_OK) return ESP_FAIL;
    if (chunk(request, "<span class='nav-icon icon-alarm' aria-hidden=true></span>对时</a>") != ESP_OK) return ESP_FAIL;
    if (chunk(request, page == WEB_UI_DEVICE
        ? "<a href=/device aria-current=page>"
        : "<a href=/device>") != ESP_OK) return ESP_FAIL;
    return chunk(request,
        "<span class='nav-icon icon-device' aria-hidden=true></span>设备状态</a></nav></aside>"
        "<div class=workspace><header class=topbar><span>设备配置</span>"
        "<span class=connection><i aria-hidden=true></i>局域网连接</span></header>"
        "<main class=content id=main>");
}

esp_err_t web_ui_end(httpd_req_t *request)
{
    if (chunk(request, "</body></html>") != ESP_OK) return ESP_FAIL;
    return chunk(request, NULL);
}

esp_err_t web_ui_asset(httpd_req_t *request)
{
    const bool style = !strcmp(request->uri, "/config.css");
    httpd_resp_set_hdr(request, "Cache-Control", "no-cache");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_type(request, style ? "text/css; charset=utf-8" : "text/javascript; charset=utf-8");
    return style ? httpd_resp_send(request, css_start, css_end - css_start)
                 : httpd_resp_send(request, js_start, js_end - js_start);
}

esp_err_t web_ui_entry(httpd_req_t *request, bool provisioning, const char *error)
{
    const char *title = provisioning ? "配置 Wi-Fi" : "Web 配置";
    if (web_ui_start(request, provisioning ? WEB_UI_WIFI : WEB_UI_LOGIN, title) != ESP_OK) return ESP_FAIL;
    if (chunk(request, provisioning
        ? "<h1>连接 Wi-Fi</h1><p class=muted>输入要让音箱连接的无线网络。</p>"
        : "<h1>Web 配置</h1><p class=muted>输入音箱屏幕上的六位登录码。</p>") != ESP_OK) return ESP_FAIL;
    if (error && (chunk(request, "<p class='notice error' role=alert>") != ESP_OK ||
                  chunk(request, error) != ESP_OK || chunk(request, "</p>") != ESP_OK)) return ESP_FAIL;
    if (chunk(request, provisioning
        ? "<form action=/ method=post class=stack data-bytes>"
          "<label class=field>Wi-Fi 名称<input name=ssid maxlength=32 data-max-bytes=32 required autocomplete=off></label>"
          "<label class=field>Wi-Fi 密码<input name=password type=password maxlength=64 data-max-bytes=64></label>"
          "<button class='btn primary' type=submit>连接</button></form>"
        : "<form action=/ method=post class=stack>"
          "<label class=field>六位登录码<input name=code inputmode=numeric pattern='[0-9]{6}' minlength=6 maxlength=6 "
          "placeholder='000000' autocomplete=one-time-code class=pin required></label>"
          "<button class='btn primary' type=submit>登录</button></form>"
          "<p class=entry-note>登录码每分钟更新。离开音箱的 Web 配置页后，浏览器会话结束。</p>") != ESP_OK ||
        chunk(request, "</main>") != ESP_OK) return ESP_FAIL;
    return web_ui_end(request);
}

esp_err_t web_ui_notice(httpd_req_t *request, const char *title, const char *message, const char *back)
{
    if (web_ui_start(request, WEB_UI_LOGIN, title) != ESP_OK ||
        chunk(request, "<h1>") != ESP_OK || chunk(request, title) != ESP_OK ||
        chunk(request, "</h1><p class=muted>") != ESP_OK || chunk(request, message) != ESP_OK ||
        chunk(request, "</p><a class='btn primary' href='") != ESP_OK || chunk(request, back) != ESP_OK ||
        chunk(request, "'>返回</a></main>") != ESP_OK) return ESP_FAIL;
    return web_ui_end(request);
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

const char *const web_day_keys[] = {"mo", "tu", "we", "th", "fr", "sa", "su"};
static const char *const day_labels[] = {"一", "二", "三", "四", "五", "六", "日"};

static esp_err_t day_fields(httpd_req_t *request, unsigned days)
{
    char field[128];
    for (unsigned day = 0; day < 7; ++day) {
        snprintf(field, sizeof(field), "<label><input type=checkbox name=%s value=1%s><span>周%s</span></label>",
                 web_day_keys[day], days & (1u << day) ? " checked" : "", day_labels[day]);
        if (chunk(request, field) != ESP_OK) return ESP_FAIL;
    }
    return ESP_OK;
}

static void repeat_summary(char out[64], unsigned days)
{
    if (days == ALARM_DAILY) strcpy(out, "每天");
    else if (days == 0x1f) strcpy(out, "周一至周五");
    else if (days == 0x60) strcpy(out, "周末");
    else {
        out[0] = 0;
        for (unsigned day = 0; day < 7; ++day) {
            if (!(days & (1u << day))) continue;
            if (out[0]) strcat(out, "、");
            strcat(out, "周");
            strcat(out, day_labels[day]);
        }
    }
}

static esp_err_t rule_start(httpd_req_t *request, bool prompt, unsigned slot, unsigned rev,
                            bool exists, bool enabled, const char *name, const char *time, const char *schedule)
{
    char line[1024];
    if (exists) {
        snprintf(line, sizeof(line),
            "<details class=rule><summary><span class=rule-time>%s</span>"
            "<span class=rule-description><span class=rule-name>%s</span><span class=rule-schedule>%s</span></span>"
            "<span class='tag%s'>%s</span></summary>",
            time, name, schedule, enabled ? " enabled" : "", enabled ? "已启用" : "已停用");
    } else {
        snprintf(line, sizeof(line),
            "<details class='rule new-rule' id=new-%s><summary><span class='btn primary'>＋ %s</span></summary>",
            prompt ? "prompt" : "alarm", prompt ? "新增语音提示" : "新增闹钟");
    }
    if (chunk(request, line) != ESP_OK) return ESP_FAIL;
    snprintf(line, sizeof(line), "<form method=post action=/ class=editor data-rule>"
             "<input type=hidden name=slot value=%u><input type=hidden name=rev value=%u>%s",
             slot, rev, prompt ? "<input type=hidden name=kind value=prompt>" : "");
    return chunk(request, line);
}

static esp_err_t rule_end(httpd_req_t *request, bool exists, unsigned days, const char *week_label)
{
    if (chunk(request, "<fieldset><legend>") != ESP_OK || chunk(request, week_label) != ESP_OK ||
        chunk(request, "</legend><div class=weekdays>") != ESP_OK || day_fields(request, days) != ESP_OK ||
        chunk(request, "</div></fieldset><p class='notice error' data-form-error role=alert hidden></p>"
                       "<div class=actions>") != ESP_OK) return ESP_FAIL;
    return chunk(request, exists
        ? "<button class='btn primary' name=action value=save>保存修改</button>"
          "<button class='btn danger' name=action value=delete formnovalidate disabled>删除</button></div></form></details>"
        : "<button class='btn primary' name=action value=save>添加</button></div></form></details>");
}

static esp_err_t alarm_form(httpd_req_t *request, const Alarm *alarm, unsigned slot, unsigned revision)
{
    char name[(ALARM_NAME_BYTES - 1) * 6 + 1], line[900], date[11], time[12], schedule[64];
    const bool exists = alarm_exists(alarm);
    escape_name(name, alarm->name);
    alarm_date_format(alarm->date, date);
    snprintf(time, sizeof(time), "%02u:%02u", exists ? alarm->hour : 7u, exists ? alarm->minute : 30u);
    if (alarm->date) snprintf(schedule, sizeof(schedule), "%s · 单次", date);
    else repeat_summary(schedule, alarm->days);
    if (rule_start(request, false, slot, revision, exists, alarm->enabled, name, time, schedule) != ESP_OK) return ESP_FAIL;
    snprintf(line, sizeof(line),
             "<div class=fields><label class=field>名称<input name=name value=\"%s\" maxlength=32 data-max-bytes=32 required></label>"
             "<label class=field>响铃时间<input type=time name=time value='%s' required></label>"
             "<label class=field>一次性日期<input type=date name=date value='%s' min='2023-01-01' max='2099-12-31'></label></div>"
             "<label class=switch><input type=checkbox name=enabled value=1%s><span>启用闹钟</span></label>",
             name, time, date, !exists || alarm->enabled ? " checked" : "");
    if (chunk(request, line) != ESP_OK) return ESP_FAIL;
    return rule_end(request, exists, !exists || alarm->date ? ALARM_DAILY : alarm->days, "日期留空时，按星期重复");
}

static esp_err_t prompt_form(httpd_req_t *request, const Prompt *prompt, unsigned slot, unsigned revision)
{
    char escaped[(PROMPT_TEXT_BYTES - 1) * 6 + 1], line[900], time[12], repeat[64], schedule[128];
    const bool exists = prompt->days != 0;
    const unsigned start = exists ? prompt->start : 9 * 60;
    snprintf(time, sizeof(time), "%02u:%02u", start / 60, start % 60);
    escape_name(escaped, prompt->text);
    repeat_summary(repeat, prompt->days);
    if (prompt->interval) {
        snprintf(schedule, sizeof(schedule), "%s · 至%s%02u:%02u · 每 %u 分钟", repeat,
                 prompt->end < start ? "次日 " : " ", (unsigned)prompt->end / 60,
                 (unsigned)prompt->end % 60, (unsigned)prompt->interval);
    } else {
        snprintf(schedule, sizeof(schedule), "%s · 开始时播报一次", repeat);
    }
    if (rule_start(request, true, slot, revision, exists, prompt->enabled, escaped, time, schedule) != ESP_OK ||
        chunk(request, "<label class=field>提示文字<textarea name=name rows=3 maxlength=96 data-max-bytes=96 "
              "required dir=auto>") != ESP_OK) return ESP_FAIL;
    if (*escaped && chunk(request, escaped) != ESP_OK) return ESP_FAIL;
    snprintf(line, sizeof(line),
             "</textarea></label><div class=fields><label class=field>开始<input type=time name=time value='%s' required></label>"
             "<label class=field>结束<input type=time name=end value='%02u:%02u'></label>"
             "<label class=field>间隔（分钟）<input type=number name=interval min=0 max=1439 value=%u></label></div>"
             "<label class=switch><input type=checkbox name=enabled value=1%s><span>启用提示</span></label>",
             time, prompt->interval ? (unsigned)prompt->end / 60 : 18u,
             prompt->interval ? (unsigned)prompt->end % 60 : 0u, (unsigned)prompt->interval,
             !exists || prompt->enabled ? " checked" : "");
    if (chunk(request, line) != ESP_OK) return ESP_FAIL;
    return rule_end(request, exists, exists ? prompt->days : ALARM_DAILY, "重复星期");
}

static esp_err_t section_status(httpd_req_t *request, bool enabled, bool time_valid, bool current, time_t next)
{
    const char *occurrence = "无排期";
    char display[48];
    if (!enabled) occurrence = "总开关已关闭";
    else if (!time_valid) occurrence = "等待对时";
    else if (!current) occurrence = "排期更新中";
    else if (next) {
        const time_t local = next + 8 * 3600;
        struct tm fields;
#ifdef _WIN32
        const bool formatted = gmtime_s(&fields, &local) == 0;
#else
        const bool formatted = gmtime_r(&local, &fields) != NULL;
#endif
        if (formatted && strftime(display, sizeof(display), "%Y-%m-%d %H:%M", &fields)) occurrence = display;
    }
    char line[640];
    snprintf(line, sizeof(line),
             "<dl class=reminder-status><div><dt>机身总开关</dt><dd><span class='tag%s'>%s</span></dd></div>"
             "<div><dt>对时状态</dt><dd><span class='tag%s'>%s</span></dd></div>"
             "<div><dt>下一次触发</dt><dd class=status-time>%s</dd></div></dl>",
             enabled ? " enabled" : "", enabled ? "已开启" : "已关闭",
             time_valid ? " enabled" : "", time_valid ? "时间有效" : "等待对时", occurrence);
    return chunk(request, line);
}

static esp_err_t section_heading(httpd_req_t *request, bool prompt, unsigned count, unsigned limit, const char *feedback)
{
    char line[512];
    snprintf(line, sizeof(line),
             "<section class=panel id=%s><div class=panel-head><div><h2>%s</h2><p class=muted>%s</p></div>"
             "<span class=quota aria-label='已用 %u 组，共 %u 组'>%u / %u 组</span></div>",
             prompt ? "prompts" : "alarms", prompt ? "语音提示" : "闹钟",
             prompt ? "间隔为 0 时只播报一次。结束早于开始时跨午夜。" : "指定日期响铃一次，也可按星期重复。",
             count, limit, count, limit);
    if (chunk(request, line) != ESP_OK) return ESP_FAIL;
    if (!feedback) return ESP_OK;
    if (chunk(request, "<div class='notice success' role=status>") != ESP_OK ||
        chunk(request, feedback) != ESP_OK) return ESP_FAIL;
    return chunk(request, "</div>");
}

esp_err_t web_ui_rules(httpd_req_t *request)
{
    AlarmList list;
    PromptList prompts;
    const unsigned revision = alarm_store_read(&list, 0);
    const unsigned prompts_revision = prompt_store_read(&prompts, 0);
    unsigned alarms_used = 0, prompts_used = 0;
    for (unsigned slot = 0; slot < ALARM_LIMIT; ++slot) alarms_used += alarm_exists(&list.slots[slot]);
    for (unsigned slot = 0; slot < PROMPT_LIMIT; ++slot) prompts_used += prompts.slots[slot].days != 0;

    const WebReminderStatus status = network_reminder_status(revision, prompts_revision);
    if (web_ui_start(request, WEB_UI_RULES, "定时提醒") != ESP_OK ||
        chunk(request, "<div class=page-head><div><h1>定时提醒</h1>"
              "<p class=muted>设置音箱的闹钟和离线语音提示。</p></div>"
              "<span class=tag>北京时间</span></div>"
              "<div class='notice info'>总开关在音箱「系统设置」中调整。刷新页面可查看最新状态。</div>") != ESP_OK) return ESP_FAIL;
    char query[32];
    const char *alarm_feedback = NULL, *prompt_feedback = NULL;
    if (httpd_req_get_url_query_str(request, query, sizeof(query)) == ESP_OK) {
        if (!strcmp(query, "result=alarm-saved")) alarm_feedback = "闹钟已保存。";
        else if (!strcmp(query, "result=alarm-deleted")) alarm_feedback = "闹钟已删除。";
        else if (!strcmp(query, "result=prompt-saved")) prompt_feedback = "语音提示已保存。";
        else if (!strcmp(query, "result=prompt-deleted")) prompt_feedback = "语音提示已删除。";
    }
    if (section_heading(request, false, alarms_used, ALARM_LIMIT, alarm_feedback) != ESP_OK ||
        section_status(request, status.alarms_enabled, status.time_valid,
                       status.alarm_revision == revision, status.next_alarm) != ESP_OK ||
        (!alarms_used && chunk(request, "<p class=empty>还没有闹钟。</p>") != ESP_OK)) return ESP_FAIL;
    unsigned free_slot = ALARM_LIMIT;
    for (unsigned slot = 0; slot < ALARM_LIMIT; ++slot) {
        if (alarm_exists(&list.slots[slot])) {
            if (alarm_form(request, &list.slots[slot], slot, revision) != ESP_OK) return ESP_FAIL;
        } else if (free_slot == ALARM_LIMIT) free_slot = slot;
    }
    if (free_slot < ALARM_LIMIT && alarm_form(request, &list.slots[free_slot], free_slot, revision) != ESP_OK) return ESP_FAIL;
    if (chunk(request, "</section>") != ESP_OK ||
        section_heading(request, true, prompts_used, PROMPT_LIMIT, prompt_feedback) != ESP_OK ||
        section_status(request, status.prompts_enabled, status.time_valid,
                       status.prompt_revision == prompts_revision, status.next_prompt) != ESP_OK ||
        (!prompts_used && chunk(request, "<p class=empty>还没有语音提示。</p>") != ESP_OK)) return ESP_FAIL;

    free_slot = PROMPT_LIMIT;
    for (unsigned slot = 0; slot < PROMPT_LIMIT; ++slot) {
        if (prompts.slots[slot].days) {
            if (prompt_form(request, &prompts.slots[slot], slot, prompts_revision) != ESP_OK) return ESP_FAIL;
        } else if (free_slot == PROMPT_LIMIT) free_slot = slot;
    }
    if (free_slot < PROMPT_LIMIT && prompt_form(request, &prompts.slots[free_slot], free_slot, prompts_revision) != ESP_OK) return ESP_FAIL;
    if (chunk(request, "</section></main></div>") != ESP_OK) return ESP_FAIL;
    return web_ui_end(request);
}

static esp_err_t station_form(httpd_req_t *request, const RadioCatalog *catalog, unsigned revision, unsigned slot)
{
    const bool exists = slot < catalog->count;
    const RadioStation *station = &catalog->stations[slot];
    char name[(RADIO_NAME_BYTES - 1) * 6 + 1] = "";
    char url[(RADIO_URL_BYTES - 1) * 6 + 1] = "";
    if (exists) {
        escape_name(name, station->name);
        escape_name(url, station->url);
    }
    char line[512];
    if (exists) {
        snprintf(line, sizeof(line),
                 "<details class='rule station-rule'><summary><span class=rule-time>%02u</span>"
                 "<span class=rule-description><span class=rule-name>%s</span><span class=rule-schedule>",
                 slot + 1, name);
        if (chunk(request, line) != ESP_OK || chunk(request, url) != ESP_OK ||
            chunk(request, "</span></span></summary>") != ESP_OK) return ESP_FAIL;
    } else if (chunk(request, "<details class='rule new-rule' id=new-station><summary>"
                       "<span class='btn primary'>＋ 新增电台</span></summary>") != ESP_OK) return ESP_FAIL;
    snprintf(line, sizeof(line),
             "<form method=post action=/radio class=editor data-bytes data-station>"
             "<input type=hidden name=slot value=%u><input type=hidden name=rev value=%u>"
             "<label class=field>电台名称<input name=name value=\"%s\" maxlength=32 data-max-bytes=32 required></label>",
             slot, revision, name);
    if (chunk(request, line) != ESP_OK ||
        chunk(request, "<label class=field>直播地址<input type=url name=url maxlength=256 required value=\"") != ESP_OK ||
        (*url && chunk(request, url) != ESP_OK) ||
        chunk(request, "\"></label><div class=actions>") != ESP_OK) return ESP_FAIL;
    if (chunk(request, exists
        ? "<button class='btn primary' name=action value=save>保存修改</button>"
        : "<button class='btn primary' name=action value=save>添加电台</button>") != ESP_OK ||
        chunk(request, "<button type=button class=btn data-probe disabled>测试地址</button>") != ESP_OK) return ESP_FAIL;
    if (exists) {
        if (chunk(request, slot ? "<button class=btn name=action value=up formnovalidate>上移</button>"
                                : "<button class=btn disabled>上移</button>") != ESP_OK ||
            chunk(request, slot + 1 < catalog->count ? "<button class=btn name=action value=down formnovalidate>下移</button>"
                                                     : "<button class=btn disabled>下移</button>") != ESP_OK ||
            chunk(request, "<button class='btn danger' name=action value=delete formnovalidate disabled>删除</button>") != ESP_OK) {
            return ESP_FAIL;
        }
    }
    return chunk(request, "</div><p class=notice role=status data-probe-status hidden></p></form></details>");
}

esp_err_t web_ui_radio(httpd_req_t *request)
{
    RadioCatalog catalog;
    const unsigned revision = radio_store_read(&catalog, 0);
    if (web_ui_start(request, WEB_UI_RADIO, "电台管理") != ESP_OK ||
        chunk(request, "<div class=page-head><div><h1>电台管理</h1>"
                       "<p class=muted>按此列表的顺序在音箱上选台。</p></div></div>"
                       "<section class=panel><div class=panel-head><div><h2>电台列表</h2>"
                       "<p class=muted>使用 HTTP(S) 的 HLS 直播媒体列表，音频需为 MPEG-TS 内的 48 kHz 双声道 AAC。</p>"
                       "</div><span class=quota>") != ESP_OK) return ESP_FAIL;
    char line[256];
    snprintf(line, sizeof(line), "%u / %u 台</span></div>", catalog.count, RADIO_STATION_LIMIT);
    if (chunk(request, line) != ESP_OK) return ESP_FAIL;
    char query[32];
    const char *feedback = NULL;
    if (httpd_req_get_url_query_str(request, query, sizeof(query)) == ESP_OK) {
        if (!strcmp(query, "result=saved")) feedback = "电台已保存。";
        else if (!strcmp(query, "result=deleted")) feedback = "电台已删除。";
        else if (!strcmp(query, "result=moved")) feedback = "电台顺序已更新。";
        else if (!strcmp(query, "result=restored")) feedback = "已恢复三个默认电台。";
    }
    if (feedback && (chunk(request, "<p class='notice success' role=status>") != ESP_OK ||
                     chunk(request, feedback) != ESP_OK || chunk(request, "</p>") != ESP_OK)) return ESP_FAIL;
    if (!catalog.count && chunk(request, "<p class=empty>还没有电台，可以新增或恢复默认。</p>") != ESP_OK) {
        return ESP_FAIL;
    }
    for (unsigned slot = 0; slot < catalog.count; ++slot) {
        if (station_form(request, &catalog, revision, slot) != ESP_OK) return ESP_FAIL;
    }
    if (catalog.count < RADIO_STATION_LIMIT && station_form(request, &catalog, revision, catalog.count) != ESP_OK) {
        return ESP_FAIL;
    }
    snprintf(line, sizeof(line),
             "<form class=station-restore method=post action=/radio data-bytes data-station>"
             "<input type=hidden name=rev value=%u>"
             "<button class=btn name=action value=restore disabled>恢复默认电台</button></form>"
             "</section></main></div>", revision);
    if (chunk(request, line) != ESP_OK) return ESP_FAIL;
    return web_ui_end(request);
}

esp_err_t web_ui_time(httpd_req_t *request)
{
    const TimeSyncStatus status = time_sync_status();
    char stamp[32] = "尚无成功记录";
    if (status.last_sync) {
        const time_t local = status.last_sync + 8 * 3600;
        struct tm fields;
#ifdef _WIN32
        const bool formatted = gmtime_s(&fields, &local) == 0;
#else
        const bool formatted = gmtime_r(&local, &fields) != NULL;
#endif
        if (formatted) strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &fields);
    }
    if (web_ui_start(request, WEB_UI_TIME, "网络对时") != ESP_OK ||
        chunk(request, "<div class=page-head><div><h1>网络对时</h1>"
                       "<p class=muted>设置音箱自动对时使用的主服务器和备用服务器。</p></div>"
                       "<span class=tag>北京时间</span></div><section class=panel>"
                       "<div class=panel-head><div><h2>对时状态</h2>"
                       "<p class=muted>刷新页面可查看最新状态。</p></div></div>") != ESP_OK) return ESP_FAIL;
    char line[768];
    const char *host = status.using_backup ? status.servers.backup : status.servers.primary;
    snprintf(line, sizeof(line),
             "<dl class=reminder-status><div><dt>设备时钟</dt><dd>%s</dd></div>"
             "<div><dt>当前请求服务器</dt><dd>%s</dd></div><div><dt>本配置最近对时</dt><dd>%s</dd></div></dl>",
             time(NULL) >= ALARM_TIME_VALID ? "时间有效" : "等待对时", status.running ? host : "等待联网或重试", stamp);
    if (chunk(request, line) != ESP_OK || chunk(request, "</section><section class=panel>"
        "<div class=panel-head><div><h2>对时服务器</h2>"
        "<p class=muted>输入域名或 IPv4 地址。测试由音箱发出，不会调整设备时间。</p></div></div>") != ESP_OK) return ESP_FAIL;
    char query[24];
    if (httpd_req_get_url_query_str(request, query, sizeof(query)) == ESP_OK && !strcmp(query, "result=saved") &&
        chunk(request, "<p class='notice success' role=status>已保存，音箱将从新的主服务器重新对时。</p>") != ESP_OK) {
        return ESP_FAIL;
    }
    snprintf(line, sizeof(line),
             "<form action=/time method=post class=stack>"
             "<input type=hidden name=rev value=%u>"
             "<label class=field>主服务器<input name=primary maxlength=63 value='%s' required></label>"
             "<div class=actions><button type=button class=btn data-time-probe=primary disabled>测试主服务器</button></div>"
             "<p class=notice role=status data-time-status=primary hidden></p>"
             "<label class=field>备用服务器<input name=backup maxlength=63 value='%s' required></label>"
             "<div class=actions><button type=button class=btn data-time-probe=backup disabled>测试备用服务器</button></div>"
             "<p class=notice role=status data-time-status=backup hidden></p>",
             status.revision, status.servers.primary, status.servers.backup);
    if (chunk(request, line) != ESP_OK ||
        chunk(request, "<div class=actions><button class='btn primary' name=action value=save>保存并重新对时</button>"
                       "</div></form>") != ESP_OK) return ESP_FAIL;
    snprintf(line, sizeof(line),
             "<form action=/time method=post class=station-restore><input type=hidden name=rev value=%u>"
             "<button class=btn name=action value=swap>互换已保存的主备服务器</button></form>"
             "</section></main></div>", status.revision);
    if (chunk(request, line) != ESP_OK) return ESP_FAIL;
    return web_ui_end(request);
}

esp_err_t web_ui_device(httpd_req_t *request, const WebDeviceStatus *status)
{
    char raw_version[33], version[(sizeof(raw_version) - 1) * 6 + 1];
    char signal[48] = "暂不可用", battery[16] = "暂不可用", days[48] = "";
    snprintf(raw_version, sizeof(raw_version), "%.32s", status->version);
    escape_name(version, raw_version);
    if (status->bars) snprintf(signal, sizeof(signal), "%d dBm · %u/3 格", status->rssi, status->bars);
    if (status->battery >= 0) snprintf(battery, sizeof(battery), "%d%%", status->battery);
    const uint64_t uptime_days = status->uptime_seconds / 86400;
    const unsigned hours = status->uptime_seconds / 3600 % 24;
    const unsigned minutes = status->uptime_seconds / 60 % 60;
    const unsigned seconds = status->uptime_seconds % 60;
    if (uptime_days) snprintf(days, sizeof(days), "%" PRIu64 " 天 ", uptime_days);

    if (web_ui_start(request, WEB_UI_DEVICE, "设备状态") != ESP_OK ||
        chunk(request, "<div class=page-head><h1>设备状态</h1><a class='btn status-refresh' href=/device>刷新状态</a></div>") != ESP_OK) {
        return ESP_FAIL;
    }
    char line[768];
    snprintf(line, sizeof(line),
             "<dl class=device-status><div class=panel><dt>固件版本</dt><dd>%s</dd></div>"
             "<div class=panel><dt>Wi-Fi 信号</dt><dd>%s</dd></div>"
             "<div class=panel><dt>本机 IP（IPv4）</dt><dd>%s</dd></div>"
             "<div class=panel><dt>电量（估算）</dt><dd>%s</dd></div>"
             "<div class=panel><dt>运行时间</dt><dd>%s%02u:%02u:%02u</dd></div></dl></main></div>",
             *version ? version : "暂不可用", signal, status->ipv4 ? status->ipv4 : "暂不可用",
             battery, days, hours, minutes, seconds);
    if (chunk(request, line) != ESP_OK) return ESP_FAIL;
    return web_ui_end(request);
}

esp_err_t web_ui_music(httpd_req_t *request)
{
    if (web_ui_start(request, WEB_UI_MUSIC, "本地音乐") != ESP_OK ||
        chunk(request, "<div class=page-head><h1>本地音乐</h1></div>"
                       "<section class=panel><div class=panel-head><div><h2>上传 MP3</h2>"
                       "<p class=muted>文件保存到 microSD 的 Music 目录。每首最多 16 MiB。</p></div></div>"
                       "<form class=stack data-music-upload><label class=field>MP3 文件"
                       "<input type=file accept='.mp3,audio/mpeg' multiple required></label>"
                       "<div class=actions><button type=submit class='btn primary' disabled>上传到 microSD</button></div>"
                       "<progress max=100 value=0 aria-label='上传进度' hidden></progress></form>"
                       "<p class=notice data-music-notice role=status hidden></p></section>"
                       "<section class=panel><div class=panel-head><div><h2>曲目列表</h2>"
                       "<p class=muted>与机身的扫描顺序一致，最多显示 64 首。</p></div>"
                       "<button type=button class=btn data-music-refresh disabled>刷新列表</button></div>"
                       "<p class=empty data-music-empty>正在读取 microSD 曲目…</p><div data-music-files></div>"
                       "<noscript><p class=muted>请启用 JavaScript 以管理曲目。</p></noscript></section>"
                       "</main></div><script src=/music.js defer></script>") != ESP_OK) return ESP_FAIL;
    return web_ui_end(request);
}
