#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#include "esp_err.h"

enum { TIME_SERVER_BYTES = 64 };
typedef struct {
    char primary[TIME_SERVER_BYTES], backup[TIME_SERVER_BYTES];
} TimeServers;

typedef struct {
    TimeServers servers;
    unsigned revision;
    bool running, using_backup;
    time_t last_sync;
} TimeSyncStatus;

typedef enum { TIME_PROBE_OK, TIME_PROBE_LOOKUP, TIME_PROBE_NETWORK, TIME_PROBE_TIMEOUT, TIME_PROBE_REPLY } TimeProbe;

esp_err_t time_sync_init(void);
TimeSyncStatus time_sync_status(void);
bool time_server_valid(const char *server);
esp_err_t time_sync_save(const TimeServers *servers, unsigned expected_revision);
void time_sync_update(bool connected, uint64_t now);
TimeProbe time_sync_probe(const char *server, unsigned *milliseconds);
