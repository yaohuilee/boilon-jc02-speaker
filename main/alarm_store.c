#include "alarm_store.h"

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"

typedef struct { uint8_t version; AlarmList list; } StoredAlarms;
typedef struct {
    uint8_t version;
    struct { uint8_t hour, minute, days, enabled; char name[ALARM_NAME_BYTES]; } slots[ALARM_LIMIT];
} StoredAlarmsV1;
typedef struct { uint8_t version; PromptList list; } StoredPrompts;
enum { STORE_VERSION = 2, PROMPT_VERSION = 1 };
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static SemaphoreHandle_t writer;
static AlarmList current;
static PromptList prompts;
static unsigned revision = 1;
static unsigned prompt_revision = 1;

static esp_err_t load_alarms(nvs_handle_t nvs)
{
    union { StoredAlarms latest; StoredAlarmsV1 legacy; uint8_t version; } saved = {0};
    size_t size = sizeof(saved);
    const esp_err_t result = nvs_get_blob(nvs, "schedule", &saved, &size);
    if (result == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (result != ESP_OK) return result;
    AlarmList list = {0};
    if (saved.version == STORE_VERSION && size == sizeof(saved.latest)) list = saved.latest.list;
    else if (saved.version == 1 && size == sizeof(saved.legacy)) {
        for (unsigned i = 0; i < ALARM_LIMIT; ++i) {
            Alarm *alarm = &list.slots[i];
            alarm->hour = saved.legacy.slots[i].hour;
            alarm->minute = saved.legacy.slots[i].minute;
            alarm->days = saved.legacy.slots[i].days;
            alarm->enabled = saved.legacy.slots[i].enabled;
            memcpy(alarm->name, saved.legacy.slots[i].name, sizeof(alarm->name));
        }
    } else return ESP_ERR_INVALID_VERSION;
    for (unsigned i = 0; i < ALARM_LIMIT; ++i) {
        const Alarm *alarm = &list.slots[i];
        if (alarm_exists(alarm) && !alarm_valid(alarm)) return ESP_ERR_INVALID_STATE;
    }
    current = list;
    return ESP_OK;
}

static esp_err_t load_prompts(nvs_handle_t nvs)
{
    StoredPrompts saved = {0};
    size_t size = sizeof(saved);
    const esp_err_t result = nvs_get_blob(nvs, "prompts", &saved, &size);
    if (result == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (result != ESP_OK) return result;
    if (size != sizeof(saved) || saved.version != PROMPT_VERSION) return ESP_ERR_INVALID_VERSION;
    for (unsigned i = 0; i < PROMPT_LIMIT; ++i) {
        const Prompt *prompt = &saved.list.slots[i];
        if (prompt->days && !prompt_valid(prompt)) return ESP_ERR_INVALID_STATE;
    }
    prompts = saved.list;
    return ESP_OK;
}

esp_err_t alarm_store_init(void)
{
    writer = xSemaphoreCreateMutex();
    if (!writer) return ESP_ERR_NO_MEM;
    nvs_handle_t nvs;
    const esp_err_t result = nvs_open("jc02_alarms", NVS_READONLY, &nvs);
    if (result == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (result != ESP_OK) return result;
    const esp_err_t alarms_result = load_alarms(nvs);
    const esp_err_t prompts_result = load_prompts(nvs);
    nvs_close(nvs);
    return alarms_result != ESP_OK ? alarms_result : prompts_result;
}

unsigned alarm_store_read(AlarmList *list, unsigned known_revision)
{
    portENTER_CRITICAL(&lock);
    const unsigned value = revision;
    if (known_revision != value) *list = current;
    portEXIT_CRITICAL(&lock);
    return value;
}

static esp_err_t save_blob(const char *key, const void *data, size_t size)
{
    nvs_handle_t nvs;
    esp_err_t result = nvs_open("jc02_alarms", NVS_READWRITE, &nvs);
    if (result != ESP_OK) return result;
    result = nvs_set_blob(nvs, key, data, size);
    if (result == ESP_OK) result = nvs_commit(nvs);
    nvs_close(nvs);
    return result;
}

esp_err_t alarm_store_save(unsigned expected_revision, unsigned slot, const Alarm *alarm)
{
    if (slot >= ALARM_LIMIT || (alarm && !alarm_valid(alarm))) return ESP_ERR_INVALID_ARG;
    if (!writer) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(writer, portMAX_DELAY);
    StoredAlarms saved = {.version = STORE_VERSION};
    if (alarm_store_read(&saved.list, 0) != expected_revision) {
        xSemaphoreGive(writer);
        return ESP_ERR_INVALID_STATE;
    }
    saved.list.slots[slot] = alarm ? *alarm : (Alarm){0};
    const esp_err_t result = save_blob("schedule", &saved, sizeof(saved));
    if (result == ESP_OK) {
        portENTER_CRITICAL(&lock);
        current = saved.list;
        if (++revision == 0) ++revision;
        portEXIT_CRITICAL(&lock);
    }
    xSemaphoreGive(writer);
    return result;
}

unsigned prompt_store_read(PromptList *list, unsigned known_revision)
{
    portENTER_CRITICAL(&lock);
    const unsigned value = prompt_revision;
    if (known_revision != value) *list = prompts;
    portEXIT_CRITICAL(&lock);
    return value;
}

esp_err_t prompt_store_save(unsigned expected_revision, unsigned slot, const Prompt *prompt)
{
    if (slot >= PROMPT_LIMIT || (prompt && !prompt_valid(prompt))) return ESP_ERR_INVALID_ARG;
    if (!writer) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(writer, portMAX_DELAY);
    StoredPrompts saved = {.version = PROMPT_VERSION};
    if (prompt_store_read(&saved.list, 0) != expected_revision) {
        xSemaphoreGive(writer);
        return ESP_ERR_INVALID_STATE;
    }
    saved.list.slots[slot] = prompt ? *prompt : (Prompt){0};
    const esp_err_t result = save_blob("prompts", &saved, sizeof(saved));
    if (result == ESP_OK) {
        portENTER_CRITICAL(&lock);
        prompts = saved.list;
        if (++prompt_revision == 0) ++prompt_revision;
        portEXIT_CRITICAL(&lock);
    }
    xSemaphoreGive(writer);
    return result;
}
