#include "web_ui.h"

#include <stdio.h>
#include <string.h>

#include "alarm_store.h"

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
    return chunk(request,
        "<span class='nav-icon icon-photo' aria-hidden=true></span>相册</a></nav></aside>"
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

static esp_err_t rule_start(httpd_req_t *request, bool prompt, unsigned slot, unsigned rev,
                            bool exists, bool enabled, const char *name, const char *time)
{
    char line[1024];
    if (exists) {
        snprintf(line, sizeof(line),
            "<details class=rule><summary><span class=rule-time>%s</span>"
            "<span class=rule-name>%s</span><span class='tag%s'>%s</span></summary>",
            time, name, enabled ? " enabled" : "", enabled ? "已启用" : "已停用");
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
    char name[(ALARM_NAME_BYTES - 1) * 6 + 1], line[900], date[11], time[12];
    const bool exists = alarm_exists(alarm);
    escape_name(name, alarm->name);
    alarm_date_format(alarm->date, date);
    snprintf(time, sizeof(time), "%02u:%02u", exists ? alarm->hour : 7u, exists ? alarm->minute : 30u);
    if (rule_start(request, false, slot, revision, exists, alarm->enabled, name, time) != ESP_OK) return ESP_FAIL;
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
    char escaped[(PROMPT_TEXT_BYTES - 1) * 6 + 1], line[900], time[12];
    const bool exists = prompt->days != 0;
    const unsigned start = exists ? prompt->start : 9 * 60;
    snprintf(time, sizeof(time), "%02u:%02u", start / 60, start % 60);
    escape_name(escaped, prompt->text);
    if (rule_start(request, true, slot, revision, exists, prompt->enabled, escaped, time) != ESP_OK ||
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

    if (web_ui_start(request, WEB_UI_RULES, "定时提醒") != ESP_OK ||
        chunk(request, "<div class=page-head><div><h1>定时提醒</h1>"
              "<p class=muted>设置音箱的闹钟和离线语音提示。</p></div>"
              "<span class=tag>北京时间</span></div>"
              "<div class='notice info'>请在音箱「系统设置」打开对应的总开关。</div>") != ESP_OK) return ESP_FAIL;
    char query[32];
    const char *alarm_feedback = NULL, *prompt_feedback = NULL;
    if (httpd_req_get_url_query_str(request, query, sizeof(query)) == ESP_OK) {
        if (!strcmp(query, "result=alarm-saved")) alarm_feedback = "闹钟已保存。";
        else if (!strcmp(query, "result=alarm-deleted")) alarm_feedback = "闹钟已删除。";
        else if (!strcmp(query, "result=prompt-saved")) prompt_feedback = "语音提示已保存。";
        else if (!strcmp(query, "result=prompt-deleted")) prompt_feedback = "语音提示已删除。";
    }
    if (section_heading(request, false, alarms_used, ALARM_LIMIT, alarm_feedback) != ESP_OK ||
        (!alarms_used && chunk(request, "<p class=empty>还没有闹钟。</p>") != ESP_OK)) return ESP_FAIL;
    unsigned free_slot = ALARM_LIMIT;
    for (unsigned slot = 0; slot < ALARM_LIMIT; ++slot) {
        if (alarm_exists(&list.slots[slot])) {
            if (alarm_form(request, &list.slots[slot], slot, revision) != ESP_OK) return ESP_FAIL;
        } else if (free_slot == ALARM_LIMIT) free_slot = slot;
    }
    if (free_slot < ALARM_LIMIT && alarm_form(request, &list.slots[free_slot], free_slot, revision) != ESP_OK) return ESP_FAIL;
    if (chunk(request, "</section>") != ESP_OK || section_heading(request, true, prompts_used, PROMPT_LIMIT, prompt_feedback) != ESP_OK ||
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
