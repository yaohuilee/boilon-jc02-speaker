#pragma once

#include "esp_err.h"
#include "render.h"

enum { NETWORK_IPV4_TEXT_SIZE = 16 };

typedef struct {
    bool alarms_enabled, prompts_enabled, time_valid;
    time_t next_alarm, next_prompt;
    unsigned alarm_revision, prompt_revision;
} WebReminderStatus;

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t network_init(void);
unsigned network_update(const Ui *ui, UiDisplayData *display);
bool network_station_ipv4(char address[NETWORK_IPV4_TEXT_SIZE]);
void network_publish_reminders(const WebReminderStatus *status);
WebReminderStatus network_reminder_status(unsigned alarm_revision, unsigned prompt_revision);
void network_stop(void);

#ifdef __cplusplus
}
#endif
