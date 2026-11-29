#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "alarm_schedule.h"

int main(void)
{
    // 2026-11-29 00:00:00 Beijing time (Sunday).
    const time_t sunday = 1795881600;
    const time_t monday = sunday + 86400;
    AlarmList list = {.slots = {
        {7, 30, 0x01, 1, "起床闹钟", 0},
        {23, 59, 0x40, 1, "晚间", 0},
        {0, 0, ALARM_DAILY, 0, "已关闭", 0},
        {7, 30, 0x01, 1, "同时", 0},
    }};
    for (unsigned i = 0; i < 4; ++i) assert(alarm_valid(&list.slots[i]));
    assert(!alarm_valid(&(Alarm){24, 0, ALARM_DAILY, 1, "Bad", 0}));
    assert(!alarm_valid(&(Alarm){0, 60, ALARM_DAILY, 1, "Bad", 0}));
    assert(!alarm_valid(&(Alarm){0, 0, 0, 1, "Bad", 0}));
    assert(!alarm_valid(&(Alarm){0, 0, ALARM_DAILY, 1, " ", 0}));
    assert(!alarm_valid(&(Alarm){0, 0, ALARM_DAILY, 1, "\xe8\xa1", 0}));
    Alarm unterminated = {0, 0, ALARM_DAILY, 1, "", 0};
    memset(unterminated.name, 'a', sizeof(unterminated.name));
    assert(!alarm_valid(&unterminated));
    assert(alarm_valid(&(Alarm){0, 0, ALARM_DAILY, 1, "01234567890123456789012345678901", 0}));

    const time_t late = monday - 60, wake = monday + 450 * 60;
    assert(!alarm_next(&list, 0).at);
    assert(alarm_next(&list, late - 1).at == late);
    assert(alarm_next(&list, late).at == wake);
    assert(alarm_next(&list, wake - 1).slot == 0);
    assert(alarm_next(&list, wake).at == late + 7 * 86400);
    assert(alarm_at(&list, late) == 1 && alarm_at(&list, wake) == 0);
    assert(alarm_at(&list, wake + 1) == -1 && alarm_at(&list, monday) == -1);
    list.slots[2].enabled = 1;
    assert(alarm_next(&list, late).at == monday && alarm_at(&list, monday) == 2);
    assert(!alarm_next(&(AlarmList){0}, wake).at);

    const uint16_t date = alarm_date_parse("2026-11-29");
    assert(date == (sunday + 8 * 3600) / 86400);
    assert(!alarm_date_parse("2026-02-29") && !alarm_date_parse("2100-01-01"));
    assert(!alarm_date_parse("2028-13-01") && !alarm_date_parse("2028-01-00"));
    char date_text[11];
    alarm_date_format(alarm_date_parse("2028-02-29"), date_text);
    assert(!strcmp(date_text, "2028-02-29"));
    alarm_date_format(alarm_date_parse("2099-12-31"), date_text);
    assert(!strcmp(date_text, "2099-12-31"));
    const Alarm once = {7, 30, 0, 1, "一次性闹钟", date};
    const time_t once_at = sunday + 450 * 60;
    assert(alarm_exists(&once) && alarm_valid(&once));
    AlarmList once_list = {.slots = {once}};
    assert(alarm_next(&once_list, sunday - 20 * 86400).at == once_at);
    assert(alarm_at(&once_list, once_at) == 0 && alarm_at(&once_list, once_at + 86400) == -1);
    assert(!alarm_next(&once_list, once_at).at);

    PromptList prompts = {.slots = {
        {23 * 60 + 45, 0, 15, 0x40, 1, "喝水时间"},
        {0, 30, 10, 0x01, 1, "休息一下"},
        {0, 0, 0, 0x01, 1, "开始"},
        {20, 0, 0, ALARM_DAILY, 0, "禁用"},
    }};
    for (unsigned i = 0; i < 4; ++i) assert(prompt_valid(&prompts.slots[i]));
    assert(!prompt_valid(&(Prompt){0, 0, 10, ALARM_DAILY, 1, "区间无效"}));
    assert(!prompt_valid(&(Prompt){0, 0, 0, ALARM_DAILY, 1, "English"}));
    assert(prompt_next(&prompts, monday - 60).at == monday);
    assert(prompt_due(&prompts, monday - 15 * 60) == 1u);
    assert(prompt_due(&prompts, monday) == 7u);
    assert(prompt_next(&prompts, monday).at == monday + 10 * 60);
    assert(prompt_due(&prompts, monday + 30 * 60) == 2u);
    assert(!prompt_due(&prompts, monday + 40 * 60));
    assert(prompt_next(&prompts, monday + 30 * 60).at == monday + 6 * 86400 + 23 * 3600 + 45 * 60);

    AlarmClock clock = {0};
    assert(!alarm_clock_tick(&clock, 0));
    assert(!alarm_clock_tick(&clock, wake));
    assert(!alarm_clock_tick(&clock, wake + 59));
    assert(alarm_clock_tick(&clock, wake + 61) == wake + 60);
    assert(!alarm_clock_tick(&clock, wake + 61));
    assert(!alarm_clock_tick(&clock, wake + 59));
    assert(!alarm_clock_tick(&clock, wake + 60));
    assert(!alarm_clock_tick(&clock, wake + 122)); // A clock step does not replay missed alarms.
    assert(!alarm_clock_tick(&clock, wake + 179));
    assert(alarm_clock_tick(&clock, wake + 180) == wake + 180);
    puts("Alarm schedule passed");
    return 0;
}
