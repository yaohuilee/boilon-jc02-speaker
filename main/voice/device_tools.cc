#include "device_tools.h"
#include "network.h"

#include <algorithm>
#include <arpa/inet.h>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <ctime>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <string_view>

#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_wifi.h"

namespace {
constexpr char tag[] = "jc02-tools";
constexpr char legacy_version[] = "2024-11-05";
constexpr char discovery_version[] = "2026-07-28";
constexpr char version_key[] = "io.modelcontextprotocol/protocolVersion";
constexpr char capabilities_key[] = "io.modelcontextprotocol/clientCapabilities";

enum class Action { Wifi, Time, Battery, Brightness, Volume, SetBrightness, SetVolume, LocalIp, PublicIp };
struct Tool {
    Action action;
    const char* name;
    const char* description;
    const char* parameter = nullptr;
    int minimum = 0;
};
constexpr Tool tools[] = {
    {Action::Wifi, "self.device.get_wifi_signal", "查看当前 Wi-Fi 连接及信号强度，返回 RSSI（dBm）和信号格数。"},
    {Action::Time, "self.device.get_time", "查询设备当前的日期、星期和北京时间。"},
    {Action::Battery, "self.device.get_battery", "查询设备估算的剩余电量百分比。"},
    {Action::Brightness, "self.screen.get_brightness", "查询屏幕当前亮度百分比。"},
    {Action::Volume, "self.audio_speaker.get_volume", "查询扬声器当前音量百分比。"},
    {Action::SetBrightness, "self.screen.set_brightness", "调整并保存屏幕亮度，提供 10 到 100 的整数百分比。", "brightness", 10},
    {Action::SetVolume, "self.audio_speaker.set_volume", "调整并保存扬声器音量，提供 0 到 100 的整数百分比，0 表示静音。", "volume"},
    {Action::LocalIp, "self.device.get_local_ip", "查询这台设备连接 Wi-Fi 后的本机局域网 IPv4 地址，例如路由器分配的地址。"},
    {Action::PublicIp, "self.device.get_public_ip", "查询这台设备当前访问互联网时，公网服务看到的出口 IPv4 地址。"},
};

struct Request { Action action; int value; uint32_t session; };
struct DeviceState { int percent; int bars; int rssi; bool connected; };
std::mutex device_mutex;
std::condition_variable device_ready;
std::optional<Request> pending;
std::optional<DeviceState> completed;

std::optional<DeviceState> request_device(Action action, int value, uint32_t session)
{
    // Only the voice worker issues requests. The UI task owns Ui and applies writes.
    std::unique_lock lock(device_mutex);
    completed.reset();
    pending = Request{action, value, session};
    if (!device_ready.wait_for(lock, std::chrono::milliseconds(750), [] { return !pending; })) {
        pending.reset();
    }
    return completed;
}

std::string json_string(const cJSON* item)
{
    std::unique_ptr<char, decltype(&cJSON_free)> text(cJSON_PrintUnformatted(item), cJSON_free);
    return text ? text.get() : "";
}

void add_server_info(cJSON* result, const char* key)
{
    auto* info = cJSON_AddObjectToObject(result, key);
    cJSON_AddStringToObject(info, "name", "JC-02");
    cJSON_AddStringToObject(info, "version", esp_app_get_description()->version);
}

void add_versions(cJSON* result)
{
    auto* versions = cJSON_AddArrayToObject(result, "supportedVersions");
    cJSON_AddItemToArray(versions, cJSON_CreateString(discovery_version));
    cJSON_AddItemToArray(versions, cJSON_CreateString(legacy_version));
}

void add_tools(cJSON* result)
{
    auto* list = cJSON_AddArrayToObject(result, "tools");
    for (const auto& tool : tools) {
        auto* item = cJSON_CreateObject();
        cJSON_AddItemToArray(list, item);
        cJSON_AddStringToObject(item, "name", tool.name);
        cJSON_AddStringToObject(item, "description", tool.description);
        auto* schema = cJSON_AddObjectToObject(item, "inputSchema");
        cJSON_AddStringToObject(schema, "type", "object");
        auto* properties = cJSON_AddObjectToObject(schema, "properties");
        if (tool.parameter) {
            auto* parameter = cJSON_AddObjectToObject(properties, tool.parameter);
            cJSON_AddStringToObject(parameter, "type", "integer");
            cJSON_AddNumberToObject(parameter, "minimum", tool.minimum);
            cJSON_AddNumberToObject(parameter, "maximum", 100);
            auto* required = cJSON_AddArrayToObject(schema, "required");
            cJSON_AddItemToArray(required, cJSON_CreateString(tool.parameter));
        }
    }
}

void add_time(cJSON* data)
{
    constexpr time_t utc_offset = 8 * 60 * 60;
    const time_t utc = time(nullptr);
    const time_t local = utc + utc_offset;
    struct tm clock{};
    const bool synchronized = utc >= 1700000000 && gmtime_r(&local, &clock);
    cJSON_AddBoolToObject(data, "synchronized", synchronized);
    if (!synchronized) return;
    char stamp[32];
    strftime(stamp, sizeof(stamp), "%Y-%m-%dT%H:%M:%S+08:00", &clock);
    constexpr const char* weekdays[] = {"星期日", "星期一", "星期二", "星期三", "星期四", "星期五", "星期六"};
    cJSON_AddStringToObject(data, "local_time", stamp);
    cJSON_AddStringToObject(data, "weekday", weekdays[clock.tm_wday]);
    cJSON_AddStringToObject(data, "timezone", "Asia/Shanghai");
}

std::string lookup_public_ipv4(const char* url, int timeout_ms, std::string_view prefix)
{
    struct Response { char text[256]{}; size_t length = 0; bool invalid = false; } response;
    esp_http_client_config_t config{};
    config.url = url;
    config.method = HTTP_METHOD_GET;
    config.timeout_ms = timeout_ms;
    config.addr_type = HTTP_ADDR_TYPE_INET;
    config.disable_auto_redirect = true;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.user_data = &response;
    config.event_handler = [](esp_http_client_event_t* event) -> esp_err_t {
        if (event->event_id != HTTP_EVENT_ON_DATA) return ESP_OK;
        auto& body = *static_cast<Response*>(event->user_data);
        if (body.invalid || event->data_len < 0 ||
            static_cast<size_t>(event->data_len) > sizeof(body.text) - body.length) {
            body.invalid = true;
            return ESP_FAIL;
        }
        if (event->data_len) {
            memcpy(body.text + body.length, event->data, event->data_len);
            body.length += event->data_len;
        }
        return ESP_OK;
    };
    auto client = esp_http_client_init(&config);
    if (!client) return {};
    const bool success = esp_http_client_perform(client) == ESP_OK && esp_http_client_get_status_code(client) == 200;
    esp_http_client_cleanup(client);
    if (!success || response.invalid) return {};

    constexpr char whitespace[] = " \t\r\n";
    std::string_view text(response.text, response.length);
    const size_t first = text.find_first_not_of(whitespace);
    if (first == std::string_view::npos || text.find('\0') != std::string_view::npos) return {};
    text = text.substr(first, text.find_last_not_of(whitespace) - first + 1);
    if (!prefix.empty()) {
        if (!text.starts_with(prefix)) return {};
        text.remove_prefix(prefix.size());
        const size_t address_start = text.find_first_not_of(whitespace);
        if (address_start == std::string_view::npos) return {};
        text.remove_prefix(address_start);
        text = text.substr(0, text.find_first_of(whitespace));
    }
    const std::string address(text);
    struct in_addr parsed{};
    return inet_pton(AF_INET, address.c_str(), &parsed) == 1 ? address : std::string{};
}

void add_ip(cJSON* data, Action action)
{
    char local[NETWORK_IPV4_TEXT_SIZE];
    const bool connected = network_station_ipv4(local);
    const bool is_public = action == Action::PublicIp;
    std::string address;
    const char* source = nullptr;
    if (connected && is_public) {
        source = "myip.ipip.net";
        address = lookup_public_ipv4("https://myip.ipip.net/", 3000, "当前 IP：");
        if (address.empty()) {
            source = "AWS Check IP";
            address = lookup_public_ipv4("https://checkip.global.api.aws/", 5000, {});
        }
    } else if (connected) {
        address = local;
    }
    cJSON_AddBoolToObject(data, "available", !address.empty());
    if (!address.empty()) {
        cJSON_AddStringToObject(data, is_public ? "public_ipv4" : "local_ipv4", address.c_str());
        if (source) cJSON_AddStringToObject(data, "source", source);
    } else {
        cJSON_AddStringToObject(data, "reason", connected ? "public_ip_lookup_failed" : "wifi_ipv4_unavailable");
    }
    ESP_LOGI(tag, "%s IPv4 %s (%s)", is_public ? "Public" : "Local",
             address.empty() ? "unavailable" : "available", source ? source : "Wi-Fi");
}

void add_device_state(cJSON* data, Action action, const DeviceState& state)
{
    switch (action) {
    case Action::Wifi:
        cJSON_AddBoolToObject(data, "connected", state.connected);
        cJSON_AddNumberToObject(data, "bars", state.bars);
        cJSON_AddNumberToObject(data, "max_bars", 3);
        if (state.connected) cJSON_AddNumberToObject(data, "rssi_dbm", state.rssi);
        break;
    case Action::Battery:
        cJSON_AddBoolToObject(data, "available", state.percent >= 0);
        if (state.percent >= 0) cJSON_AddNumberToObject(data, "battery_percent", state.percent);
        break;
    case Action::Brightness: case Action::SetBrightness:
        cJSON_AddNumberToObject(data, "brightness_percent", state.percent);
        break;
    case Action::Volume: case Action::SetVolume:
        cJSON_AddNumberToObject(data, "volume_percent", state.percent);
        break;
    default: break;
    }
}
}

std::string device_tools_handle(const cJSON* request, uint32_t session)
{
    const auto* id = cJSON_GetObjectItemCaseSensitive(request, "id");
    if (!id) return {};  // Notifications never execute device actions.
    std::unique_ptr<cJSON, decltype(&cJSON_Delete)> envelope(cJSON_CreateObject(), cJSON_Delete);
    if (!envelope) return {};
    cJSON_AddStringToObject(envelope.get(), "jsonrpc", "2.0");
    const auto error = [&](int code, const char* message) {
        cJSON_DeleteItemFromObjectCaseSensitive(envelope.get(), "result");
        auto* item = cJSON_AddObjectToObject(envelope.get(), "error");
        cJSON_AddNumberToObject(item, "code", code);
        cJSON_AddStringToObject(item, "message", message);
        return json_string(envelope.get());
    };
    if (cJSON_IsString(id)) {
        cJSON_AddStringToObject(envelope.get(), "id", id->valuestring);
    } else if (cJSON_IsNumber(id) && std::abs(id->valuedouble) <= 9007199254740991.0 &&
               std::trunc(id->valuedouble) == id->valuedouble) {
        const auto number = std::to_string(static_cast<int64_t>(id->valuedouble));
        cJSON_AddRawToObject(envelope.get(), "id", number.c_str());
    } else {
        cJSON_AddNullToObject(envelope.get(), "id");
        return error(-32600, "Invalid request ID");
    }

    const auto* rpc = cJSON_GetObjectItemCaseSensitive(request, "jsonrpc");
    const auto* method = cJSON_GetObjectItemCaseSensitive(request, "method");
    if (!cJSON_IsString(rpc) || std::string_view(rpc->valuestring) != "2.0" || !cJSON_IsString(method)) {
        return error(-32600, "Invalid request");
    }
    const std::string_view name(method->valuestring);
    if (name.starts_with("notifications/")) return {};
    const auto* params = cJSON_GetObjectItemCaseSensitive(request, "params");
    const auto* meta = cJSON_GetObjectItemCaseSensitive(params, "_meta");
    if ((params && !cJSON_IsObject(params)) || (meta && !cJSON_IsObject(meta))) {
        return error(-32602, "Invalid params");
    }
    const auto* protocol = cJSON_GetObjectItemCaseSensitive(meta, version_key);
    const auto* capabilities = cJSON_GetObjectItemCaseSensitive(meta, capabilities_key);
    const bool modern = name == "server/discover" || protocol || capabilities;
    if (modern && (!cJSON_IsString(protocol) || !cJSON_IsObject(capabilities))) {
        return error(-32602, "Missing MCP request metadata");
    }
    if (modern && std::string_view(protocol->valuestring) != discovery_version) {
        return error(-32022, "Unsupported protocol version");
    }

    auto* result = cJSON_AddObjectToObject(envelope.get(), "result");
    if (modern) {
        cJSON_AddStringToObject(result, "resultType", "complete");
        auto* metadata = cJSON_AddObjectToObject(result, "_meta");
        add_server_info(metadata, "io.modelcontextprotocol/serverInfo");
    }
    if (name == "initialize" && !modern) {
        cJSON_AddStringToObject(result, "protocolVersion", legacy_version);
        cJSON_AddObjectToObject(cJSON_AddObjectToObject(result, "capabilities"), "tools");
        add_server_info(result, "serverInfo");
    } else if (name == "server/discover") {
        add_versions(result);
        cJSON_AddObjectToObject(cJSON_AddObjectToObject(result, "capabilities"), "tools");
    } else if (name == "tools/list") {
        const auto* cursor = cJSON_GetObjectItemCaseSensitive(params, "cursor");
        if (cursor && (!cJSON_IsString(cursor) || *cursor->valuestring)) return error(-32602, "Invalid cursor");
        add_tools(result);
    } else if (name == "tools/call") {
        if (!session) return error(-32603, "No active voice session");
        const auto* tool_name = cJSON_GetObjectItemCaseSensitive(params, "name");
        const auto* arguments = cJSON_GetObjectItemCaseSensitive(params, "arguments");
        if (!cJSON_IsString(tool_name) || (arguments && !cJSON_IsObject(arguments))) {
            return error(-32602, "Invalid tool name or arguments");
        }
        const auto* tool = std::find_if(std::begin(tools), std::end(tools), [&](const Tool& entry) {
            return std::string_view(entry.name) == tool_name->valuestring;
        });
        if (tool == std::end(tools)) return error(-32602, "Unknown tool");
        int value = 0;
        if (tool->parameter) {
            const auto* argument = cJSON_GetObjectItemCaseSensitive(arguments, tool->parameter);
            if (!cJSON_IsNumber(argument) || !std::isfinite(argument->valuedouble) ||
                argument->valuedouble < tool->minimum || argument->valuedouble > 100 ||
                argument->valuedouble != argument->valueint) {
                return error(-32602, "Argument must be an integer in the tool's allowed range");
            }
            value = argument->valueint;
        }
        std::unique_ptr<cJSON, decltype(&cJSON_Delete)> data(cJSON_CreateObject(), cJSON_Delete);
        if (!data) return error(-32603, "Cannot allocate tool result");
        if (tool->action == Action::Time) {
            add_time(data.get());
        } else if (tool->action == Action::LocalIp || tool->action == Action::PublicIp) {
            add_ip(data.get(), tool->action);
        } else {
            const auto state = request_device(tool->action, value, session);
            if (!state) return error(-32603, "Device UI is unavailable");
            add_device_state(data.get(), tool->action, *state);
        }
        auto* content = cJSON_AddArrayToObject(result, "content");
        auto* item = cJSON_CreateObject();
        cJSON_AddItemToArray(content, item);
        cJSON_AddStringToObject(item, "type", "text");
        cJSON_AddStringToObject(item, "text", json_string(data.get()).c_str());
        ESP_LOGI(tag, "MCP tool %s", tool->name);
    } else {
        return error(-32601, "Method not supported");
    }
    if (modern && (name == "server/discover" || name == "tools/list")) {
        cJSON_AddNumberToObject(result, "ttlMs", 60000);
        cJSON_AddStringToObject(result, "cacheScope", "private");
    }
    return json_string(envelope.get());
}

extern "C" void voice_device_tools_update(Ui *ui, int battery_percent)
{
    const std::lock_guard lock(device_mutex);
    if (!pending) return;
    const auto request = *pending;
    if (ui->screen == UI_AI && ui->voice_active && ui->voice_session == request.session) {
        DeviceState state{};
        switch (request.action) {
        case Action::Wifi: {
            wifi_ap_record_t ap;
            state.connected = ui->signal && esp_wifi_sta_get_ap_info(&ap) == ESP_OK;
            if (state.connected) {
                state.bars = ui->signal;
                state.rssi = ap.rssi;
            }
            break;
        }
        case Action::Battery: state.percent = battery_percent; break;
        case Action::Brightness: state.percent = ui_backlight(ui); break;
        case Action::Volume: state.percent = ui_volume(ui); break;
        case Action::SetBrightness: case Action::SetVolume: {
            const bool brightness = request.action == Action::SetBrightness;
            auto& saved = brightness ? ui->prefs.brightness : ui->prefs.volume;
            if (saved != request.value) {
                saved = request.value;
                ++ui->prefs_revision;
                ++ui->draw_revision;
            }
            if (!brightness && ui->volume_overlay && ui->level != request.value) {
                ui->level = request.value;
                ++ui->draw_revision;
            }
            state.percent = saved;
            break;
        }
        default: break;
        }
        completed = state;
    }
    pending.reset();
    device_ready.notify_one();
}
