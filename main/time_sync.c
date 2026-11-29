#include "time_sync.h"

#include <errno.h>
#include <stdatomic.h>
#include <string.h>
#include <strings.h>

#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include "nvs.h"

static const char *const TAG = "jc02-network";
static const TimeServers defaults = {.primary = "ntp.aliyun.com", .backup = "ntp.tencent.com"};
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static TimeSyncStatus status = {.revision = 1};
static TimeServers running_servers;
static unsigned running_revision;
static bool started, using_backup;
static uint64_t retry_at, deadline;
enum { SYNC_WINDOW_MS = 10000, PAIR_RETRY_MS = 20000 };
static atomic_bool synced;

static bool alnum_ascii(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

bool time_server_valid(const char *server)
{
    const size_t size = strnlen(server, TIME_SERVER_BYTES);
    if (!size || size >= TIME_SERVER_BYTES || !alnum_ascii(server[0]) || !alnum_ascii(server[size - 1])) return false;
    bool numeric = true;
    for (size_t i = 0; i < size; ++i) {
        const char c = server[i];
        if (!alnum_ascii(c) && c != '-' && c != '.') return false;
        if (c == '.' && (!i || !alnum_ascii(server[i - 1]) || !alnum_ascii(server[i + 1]))) return false;
        if ((c < '0' || c > '9') && c != '.') numeric = false;
    }
    if (numeric) {
        struct in_addr address;
        return inet_pton(AF_INET, server, &address) == 1;
    }
    return true;
}

static bool servers_valid(const TimeServers *servers)
{
    return time_server_valid(servers->primary) && time_server_valid(servers->backup) &&
           strcasecmp(servers->primary, servers->backup) != 0;
}

esp_err_t time_sync_init(void)
{
    status.servers = defaults;
    nvs_handle_t nvs;
    esp_err_t result = nvs_open("jc02_ntp", NVS_READONLY, &nvs);
    if (result == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (result != ESP_OK) return result;
    TimeServers saved = {0};
    size_t length = sizeof(saved);
    result = nvs_get_blob(nvs, "servers", &saved, &length);
    nvs_close(nvs);
    if (result == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (result != ESP_OK) return result;
    if (length != sizeof(saved) || !servers_valid(&saved)) return ESP_ERR_INVALID_STATE;
    status.servers = saved;
    return ESP_OK;
}

TimeSyncStatus time_sync_status(void)
{
    portENTER_CRITICAL(&lock);
    const TimeSyncStatus snapshot = status;
    portEXIT_CRITICAL(&lock);
    return snapshot;
}

// The Web server is the sole writer of server settings.
esp_err_t time_sync_save(const TimeServers *servers, unsigned expected_revision)
{
    if (!servers_valid(servers)) return ESP_ERR_INVALID_ARG;
    if (time_sync_status().revision != expected_revision) return ESP_ERR_INVALID_STATE;
    nvs_handle_t nvs;
    esp_err_t result = nvs_open("jc02_ntp", NVS_READWRITE, &nvs);
    if (result != ESP_OK) return result;
    result = nvs_set_blob(nvs, "servers", servers, sizeof(*servers));
    if (result == ESP_OK) result = nvs_commit(nvs);
    nvs_close(nvs);
    if (result == ESP_OK) {
        portENTER_CRITICAL(&lock);
        status.servers = *servers;
        if (++status.revision == 0) ++status.revision;
        status.running = false;
        status.last_sync = 0;
        portEXIT_CRITICAL(&lock);
    }
    return result;
}

static void time_synchronized(struct timeval *value)
{
    atomic_store(&synced, true);
}

void time_sync_update(bool connected, uint64_t now)
{
    const TimeSyncStatus saved = time_sync_status();
    if (running_revision != saved.revision || !connected) {
        if (started) esp_netif_sntp_deinit();
        started = using_backup = false;
        atomic_store(&synced, false);
        retry_at = 0;
        running_revision = saved.revision;
    }

    bool updated = atomic_exchange(&synced, false);
    if (updated) deadline = now + CONFIG_LWIP_SNTP_UPDATE_DELAY + SYNC_WINDOW_MS;
    if (started && now >= deadline) {
        esp_netif_sntp_deinit();
        started = false;
        atomic_store(&synced, false);
        using_backup = !using_backup;
        retry_at = now + (using_backup ? 0 : PAIR_RETRY_MS);
    }

    if (connected && !started && now >= retry_at) {
        running_servers = saved.servers;
        const char *host = using_backup ? running_servers.backup : running_servers.primary;
        // lwIP keeps its last slot index across restarts. Put the chosen host in both
        // slots and handle failover here so every settings change tries the new primary.
        esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(2, ESP_SNTP_SERVER_LIST(host, host));
        config.sync_cb = time_synchronized;
        config.wait_for_sync = false;
        started = esp_netif_sntp_init(&config) == ESP_OK;
        deadline = now + SYNC_WINDOW_MS;
        retry_at = now + 5000;
        if (started) ESP_LOGI(TAG, "SNTP trying %s: %s", using_backup ? "backup" : "primary", host);
        if (atomic_exchange(&synced, false)) {
            updated = true;
            deadline = now + CONFIG_LWIP_SNTP_UPDATE_DELAY + SYNC_WINDOW_MS;
        }
    }
    const time_t utc = updated ? time(NULL) : 0;
    portENTER_CRITICAL(&lock);
    if (status.revision == running_revision) {
        status.running = started;
        status.using_backup = using_backup;
        if (updated) status.last_sync = utc;
    }
    portEXIT_CRITICAL(&lock);
    if (!updated) return;

    struct tm calendar;
    char stamp[21];
    if (!gmtime_r(&utc, &calendar) || !strftime(stamp, sizeof(stamp), "%Y-%m-%dT%H:%M:%SZ", &calendar)) return;
    ESP_LOGI(TAG, "SNTP synchronized: %s, server=%s",
             stamp, using_backup ? running_servers.backup : running_servers.primary);
}

static bool valid_reply(const uint8_t reply[48], const uint8_t token[8])
{
    const unsigned version = (reply[0] >> 3) & 7;
    const uint8_t zero[8] = {0};
    return (reply[0] & 7) == 4 && (version == 3 || version == 4) && (reply[0] >> 6) != 3 &&
           reply[1] >= 1 && reply[1] <= 15 && !memcmp(reply + 24, token, 8) &&
           memcmp(reply + 40, zero, 8);
}

TimeProbe time_sync_probe(const char *server, unsigned *milliseconds)
{
    if (!time_server_valid(server)) return TIME_PROBE_LOOKUP;
    const struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_DGRAM, .ai_protocol = IPPROTO_UDP};
    struct addrinfo *address = NULL;
    if (getaddrinfo(server, "123", &hints, &address) != 0 || !address) return TIME_PROBE_LOOKUP;
    const int fd = socket(address->ai_family, address->ai_socktype, address->ai_protocol);
    TimeProbe result = TIME_PROBE_NETWORK;
    if (fd >= 0) {
        const struct timeval timeout = {.tv_sec = 2};
        if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == 0 &&
            connect(fd, address->ai_addr, address->ai_addrlen) == 0) {
            uint8_t packet[48] = {0x23}; // NTP version 4, client mode.
            const time_t now = time(NULL);
            const uint32_t seconds = htonl((uint32_t)((now > 0 ? (uint64_t)now : 0) + 2208988800ULL));
            memcpy(packet + 40, &seconds, sizeof(seconds));
            esp_fill_random(packet + 44, 4);
            const int64_t started_at = esp_timer_get_time();
            if (send(fd, packet, sizeof(packet), 0) == sizeof(packet)) {
                uint8_t reply[48];
                const int size = recv(fd, reply, sizeof(reply), 0);
                if (size < 0) {
                    result = (errno == EAGAIN || errno == EWOULDBLOCK) ? TIME_PROBE_TIMEOUT : TIME_PROBE_NETWORK;
                } else if (size < sizeof(reply) || !valid_reply(reply, packet + 40)) {
                    result = TIME_PROBE_REPLY;
                } else {
                    *milliseconds = (unsigned)((esp_timer_get_time() - started_at + 500) / 1000);
                    result = TIME_PROBE_OK;
                }
            }
        }
        close(fd);
    }
    freeaddrinfo(address);
    return result;
}
