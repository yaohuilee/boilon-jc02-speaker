#pragma once

#include "alarm_schedule.h"
#include "esp_err.h"

esp_err_t alarm_store_init(void);
// Copies only if the saved revision differs from known_revision. Pass zero for a fresh snapshot.
unsigned alarm_store_read(AlarmList *list, unsigned known_revision);
// Writes from the device and Web reject stale revisions before updating NVS.
esp_err_t alarm_store_save(unsigned revision, unsigned slot, const Alarm *alarm);
unsigned prompt_store_read(PromptList *list, unsigned known_revision);
esp_err_t prompt_store_save(unsigned revision, unsigned slot, const Prompt *prompt);
