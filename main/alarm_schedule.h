#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

enum { ALARM_LIMIT = 8, ALARM_NAME_BYTES = 33, ALARM_DAILY = 0x7f, ALARM_TIME_VALID = 1700000000 };
enum { PROMPT_LIMIT = 8, PROMPT_TEXT_BYTES = 97 };

typedef struct {
    uint8_t hour, minute, days, enabled; // Monday through Sunday in bits 0–6.
    char name[ALARM_NAME_BYTES];
    uint16_t date; // Beijing calendar day since 1970 for a one-time alarm.
} Alarm;

typedef struct { Alarm slots[ALARM_LIMIT]; } AlarmList;
typedef struct {
    uint16_t start, end, interval; // Minutes after midnight. Zero interval means one trigger at start.
    uint8_t days, enabled;
    char text[PROMPT_TEXT_BYTES];
} Prompt;
typedef struct { Prompt slots[PROMPT_LIMIT]; } PromptList;
typedef struct { time_t previous, latest_minute; } AlarmClock;
typedef struct { time_t at; unsigned slot; } AlarmOccurrence;

bool alarm_valid(const Alarm *alarm);
bool alarm_exists(const Alarm *alarm);
uint16_t alarm_date_parse(const char *date);
void alarm_date_format(uint16_t day, char output[11]);
AlarmOccurrence alarm_next(const AlarmList *list, time_t utc);
time_t alarm_clock_tick(AlarmClock *clock, time_t utc);
int alarm_at(const AlarmList *list, time_t boundary);
bool prompt_valid(const Prompt *prompt);
AlarmOccurrence prompt_next(const PromptList *list, time_t utc);
unsigned prompt_due(const PromptList *list, time_t boundary);
