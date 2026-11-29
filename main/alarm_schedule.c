#include "alarm_schedule.h"

#include <stdio.h>
#include <string.h>

enum {
    DAY_MINUTES = 1440, LOCAL_OFFSET = 8 * 60, GRACE_SECONDS = 3,
    FIRST_DATE = 19358, END_DATE = 47482, FIRST_YEAR = 2023, END_YEAR = 2100,
};

static bool text_valid(const char *value, unsigned capacity, bool speech)
{
    const unsigned char *name = (const unsigned char *)value;
    bool visible = false;
    for (unsigned i = 0; i < capacity; ++i) {
        const unsigned c = name[i];
        if (!c) return visible;
        if (c >= 32 && c <= 126) {
            visible |= speech ? c >= '0' && c <= '9' : c != ' ';
            continue;
        }
        if (c < 0xe0 || c > 0xef || i + 2 >= capacity) return false;
        const unsigned b = name[i + 1], a = name[i + 2];
        if ((b & 0xc0) != 0x80 || (a & 0xc0) != 0x80) return false;
        const unsigned code = ((c & 15) << 12) | ((b & 63) << 6) | (a & 63);
        if (!((code >= 0x4e00 && code < 0xa000) || (code >= 0x3000 && code < 0x3040) ||
              (code >= 0xff00 && code < 0xfff0))) return false;
        visible |= !speech || (code >= 0x4e00 && code < 0xa000);
        i += 2;
    }
    return false;
}

bool alarm_exists(const Alarm *alarm)
{
    return alarm->days || alarm->date;
}

bool alarm_valid(const Alarm *alarm)
{
    if (alarm->hour >= 24 || alarm->minute >= 60 || alarm->enabled > 1) return false;
    if (alarm->date ? (alarm->days || alarm->date < FIRST_DATE || alarm->date >= END_DATE)
                    : (!alarm->days || alarm->days > ALARM_DAILY)) return false;
    return text_valid(alarm->name, sizeof(alarm->name), false);
}

static unsigned year_length(unsigned year)
{
    return 365 + (year % 4 == 0);
}

static unsigned month_length(unsigned year, unsigned month)
{
    static const uint8_t days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return days[month - 1] + (month == 2 && year % 4 == 0);
}

uint16_t alarm_date_parse(const char *date)
{
    if (strlen(date) != 10 || date[4] != '-' || date[7] != '-') return 0;
    for (unsigned i = 0; i < 10; ++i) {
        if (i != 4 && i != 7 && (date[i] < '0' || date[i] > '9')) return 0;
    }
    const unsigned year = (date[0] - '0') * 1000 + (date[1] - '0') * 100 + (date[2] - '0') * 10 + date[3] - '0';
    const unsigned month = (date[5] - '0') * 10 + date[6] - '0';
    const unsigned day = (date[8] - '0') * 10 + date[9] - '0';
    if (year < FIRST_YEAR || year >= END_YEAR || !month || month > 12 ||
        !day || day > month_length(year, month)) return 0;
    unsigned result = FIRST_DATE + day - 1;
    for (unsigned y = FIRST_YEAR; y < year; ++y) result += year_length(y);
    for (unsigned m = 1; m < month; ++m) result += month_length(year, m);
    return (uint16_t)result;
}

void alarm_date_format(uint16_t date, char output[11])
{
    output[0] = 0;
    if (date < FIRST_DATE || date >= END_DATE) return;
    unsigned year = FIRST_YEAR, month = 1, day = date - FIRST_DATE;
    while (day >= year_length(year)) day -= year_length(year++);
    while (day >= month_length(year, month)) day -= month_length(year, month++);
    snprintf(output, 11, "%04u-%02u-%02u", year % 10000, month % 100, (day + 1) % 100);
}

static unsigned weekday_mask(time_t local_day)
{
    // 1970-01-01 was Thursday.
    return 1u << ((local_day + 3) % 7);
}

AlarmOccurrence alarm_next(const AlarmList *list, time_t utc)
{
    AlarmOccurrence next = {0};
    if (utc < ALARM_TIME_VALID) return next;
    const time_t now = utc / 60 + LOCAL_OFFSET;
    const time_t day = now / DAY_MINUTES;
    for (unsigned i = 0; i < ALARM_LIMIT; ++i) {
        const Alarm *alarm = &list->slots[i];
        if (!alarm->enabled || !alarm->date) continue;
        const time_t minute = (time_t)alarm->date * DAY_MINUTES + alarm->hour * 60 + alarm->minute;
        const time_t at = (minute - LOCAL_OFFSET) * 60;
        if (minute > now && (!next.at || at < next.at)) next = (AlarmOccurrence){at, i};
    }
    for (unsigned offset = 0; offset <= 7; ++offset) {
        const time_t local_day = day + offset;
        if (next.at && (next.at / 60 + LOCAL_OFFSET) / DAY_MINUTES < local_day) break;
        const unsigned mask = weekday_mask(local_day);
        for (unsigned i = 0; i < ALARM_LIMIT; ++i) {
            const Alarm *alarm = &list->slots[i];
            if (!alarm->enabled || !(alarm->days & mask)) continue;
            const time_t minute = local_day * DAY_MINUTES + alarm->hour * 60 + alarm->minute;
            const time_t at = (minute - LOCAL_OFFSET) * 60;
            if (minute > now && (!next.at || at < next.at || (at == next.at && i < next.slot))) {
                next = (AlarmOccurrence){at, i};
            }
        }
    }
    return next;
}

time_t alarm_clock_tick(AlarmClock *clock, time_t utc)
{
    const time_t previous = clock->previous;
    if (previous == utc) return 0;
    clock->previous = utc;
    if (utc < ALARM_TIME_VALID) return 0;
    const time_t boundary = utc - utc % 60;
    if (boundary <= clock->latest_minute) return 0;
    clock->latest_minute = boundary;
    if (previous < ALARM_TIME_VALID || previous >= boundary || utc - previous > GRACE_SECONDS) return 0;
    return boundary;
}

int alarm_at(const AlarmList *list, time_t boundary)
{
    if (boundary < ALARM_TIME_VALID || boundary % 60) return -1;
    const time_t local = boundary / 60 + LOCAL_OFFSET;
    const unsigned mask = weekday_mask(local / DAY_MINUTES);
    const unsigned minute = local % DAY_MINUTES;
    for (unsigned i = 0; i < ALARM_LIMIT; ++i) {
        const Alarm *alarm = &list->slots[i];
        const bool repeats = alarm->date ? alarm->date == local / DAY_MINUTES : (alarm->days & mask) != 0;
        if (alarm->enabled && repeats && (unsigned)alarm->hour * 60 + alarm->minute == minute) {
            return (int)i;
        }
    }
    return -1;
}

bool prompt_valid(const Prompt *prompt)
{
    return prompt->days && prompt->days <= ALARM_DAILY && prompt->enabled <= 1 &&
           prompt->start < DAY_MINUTES &&
           (!prompt->interval || (prompt->interval < DAY_MINUTES &&
            prompt->end < DAY_MINUTES && prompt->end != prompt->start)) &&
           text_valid(prompt->text, sizeof(prompt->text), true);
}

static unsigned prompt_span(const Prompt *prompt)
{
    return prompt->interval ? (prompt->end + DAY_MINUTES - prompt->start) % DAY_MINUTES : 0;
}

AlarmOccurrence prompt_next(const PromptList *list, time_t utc)
{
    AlarmOccurrence next = {0};
    if (utc < ALARM_TIME_VALID) return next;
    const time_t now = utc / 60 + LOCAL_OFFSET;
    const time_t day = now / DAY_MINUTES;
    // A window from yesterday can extend into today.
    for (int offset = -1; offset <= 7; ++offset) {
        const time_t local_day = day + offset;
        if (next.at && (next.at / 60 + LOCAL_OFFSET) / DAY_MINUTES < local_day) break;
        const unsigned mask = weekday_mask(local_day);
        for (unsigned i = 0; i < PROMPT_LIMIT; ++i) {
            const Prompt *prompt = &list->slots[i];
            if (!prompt->enabled || !(prompt->days & mask)) continue;
            const time_t start = local_day * DAY_MINUTES + prompt->start;
            time_t minute = start;
            if (minute <= now) {
                if (!prompt->interval) continue;
                minute += ((now - start) / prompt->interval + 1) * prompt->interval;
                if (minute - start > prompt_span(prompt)) continue;
            }
            const time_t at = (minute - LOCAL_OFFSET) * 60;
            if (!next.at || at < next.at || (at == next.at && i < next.slot)) next = (AlarmOccurrence){at, i};
        }
    }
    return next;
}

unsigned prompt_due(const PromptList *list, time_t boundary)
{
    if (boundary < ALARM_TIME_VALID || boundary % 60) return 0;
    const time_t local = boundary / 60 + LOCAL_OFFSET;
    const time_t day = local / DAY_MINUTES;
    unsigned due = 0;
    for (unsigned i = 0; i < PROMPT_LIMIT; ++i) {
        const Prompt *prompt = &list->slots[i];
        if (!prompt->enabled) continue;
        time_t start_day = day;
        int delta = (int)(local % DAY_MINUTES) - prompt->start;
        if (delta < 0) {
            --start_day;
            delta += DAY_MINUTES;
        }
        if (!(prompt->days & weekday_mask(start_day))) continue;
        if (!delta || (prompt->interval && (unsigned)delta <= prompt_span(prompt) && delta % prompt->interval == 0)) {
            due |= 1u << i;
        }
    }
    return due;
}
