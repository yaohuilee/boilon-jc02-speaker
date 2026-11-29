#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { RADIO_STATION_LIMIT = 8, RADIO_NAME_BYTES = 33, RADIO_URL_BYTES = 257 };
typedef enum { STATION_ECONOMY, STATION_CHINA, STATION_MUSIC } UiStation;

typedef struct {
    uint32_t id;
    char name[RADIO_NAME_BYTES];
    char url[RADIO_URL_BYTES];
} RadioStation;

typedef struct {
    unsigned count;
    RadioStation stations[RADIO_STATION_LIMIT];
} RadioCatalog;

extern const RadioCatalog radio_defaults;

bool radio_url_valid(const char *url);
bool radio_station_valid(const RadioStation *station);
