#include "chime_schedule.h"

enum { HOUR_SECONDS = 3600, VALID_TIME = 1700000000, CLOCK_TOLERANCE = 3 };

int chime_local_hour(time_t utc)
{
    return utc >= VALID_TIME ? (int)((utc / HOUR_SECONDS + 8) % 24) : -1;
}

bool chime_hour_enabled(UiChime mode, unsigned hour)
{
    if (hour >= 24) return false;
    if (mode == UI_CHIME_VOICE) return true;
    return mode == UI_CHIME_BELL && hour >= 8 && hour <= 21 && hour != 13;
}

time_t chime_clock_tick(ChimeClock *clock, time_t utc)
{
    const time_t previous = clock->previous;
    if (utc == previous) return 0;
    clock->previous = utc;
    if (utc < VALID_TIME) return 0;
    const time_t boundary = utc - utc % HOUR_SECONDS;
    if (boundary <= clock->latest_hour) return 0;
    clock->latest_hour = boundary;
    if (previous < VALID_TIME || previous >= boundary || utc - previous > CLOCK_TOLERANCE) return 0;
    return boundary;
}
