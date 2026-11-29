#include "radio_store.h"

#include <stdlib.h>

#include "freertos/FreeRTOS.h"
#include "nvs.h"

typedef struct { uint32_t version; RadioCatalog catalog; } StoredRadio;
enum { RADIO_STORE_VERSION = 1 };
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static RadioCatalog catalog;
static unsigned revision;

static bool catalog_valid(const RadioCatalog *value)
{
    if (value->count > RADIO_STATION_LIMIT) return false;
    for (unsigned i = 0; i < value->count; ++i) {
        if (!value->stations[i].id || !radio_station_valid(&value->stations[i])) return false;
        for (unsigned j = 0; j < i; ++j) {
            if (value->stations[i].id == value->stations[j].id) return false;
        }
    }
    return true;
}

esp_err_t radio_store_init(void)
{
    catalog = radio_defaults;
    revision = 1;
    nvs_handle_t nvs;
    esp_err_t result = nvs_open("jc02_radio", NVS_READONLY, &nvs);
    if (result == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (result != ESP_OK) return result;
    StoredRadio *stored = malloc(sizeof(*stored));
    if (!stored) {
        nvs_close(nvs);
        return ESP_ERR_NO_MEM;
    }
    size_t length = sizeof(*stored);
    result = nvs_get_blob(nvs, "stations", stored, &length);
    nvs_close(nvs);
    if (result == ESP_OK) {
        if (length == sizeof(*stored) && stored->version == RADIO_STORE_VERSION && catalog_valid(&stored->catalog)) {
            catalog = stored->catalog;
        } else {
            result = ESP_ERR_INVALID_STATE;
        }
    }
    free(stored);
    return result == ESP_ERR_NVS_NOT_FOUND ? ESP_OK : result;
}

unsigned radio_store_read(RadioCatalog *out, unsigned known_revision)
{
    portENTER_CRITICAL(&lock);
    const unsigned current = revision;
    if (current != known_revision) *out = catalog;
    portEXIT_CRITICAL(&lock);
    return current;
}

// The authenticated Web server is the sole writer.
esp_err_t radio_store_save(const RadioCatalog *value, unsigned expected_revision)
{
    if (!catalog_valid(value)) return ESP_ERR_INVALID_ARG;
    portENTER_CRITICAL(&lock);
    const unsigned current = revision;
    portEXIT_CRITICAL(&lock);
    if (current != expected_revision) return ESP_ERR_INVALID_STATE;

    nvs_handle_t nvs;
    esp_err_t result = nvs_open("jc02_radio", NVS_READWRITE, &nvs);
    if (result != ESP_OK) return result;
    const StoredRadio stored = {.version = RADIO_STORE_VERSION, .catalog = *value};
    result = nvs_set_blob(nvs, "stations", &stored, sizeof(stored));
    if (result == ESP_OK) result = nvs_commit(nvs);
    nvs_close(nvs);
    if (result == ESP_OK) {
        portENTER_CRITICAL(&lock);
        catalog = *value;
        if (++revision == 0) ++revision;
        portEXIT_CRITICAL(&lock);
    }
    return result;
}
