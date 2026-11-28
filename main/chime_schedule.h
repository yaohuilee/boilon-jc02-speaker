#pragma once

#include <time.h>

#include "ui.h"

enum { CHIME_GRACE_SECONDS = 30 };

typedef struct {
    time_t previous;
    time_t latest_hour;
} ChimeClock;

int chime_local_hour(time_t utc);
bool chime_hour_enabled(UiChime mode, unsigned hour);
// Returns the UTC boundary crossed by the clock, or zero.
time_t chime_clock_tick(ChimeClock *clock, time_t utc);
