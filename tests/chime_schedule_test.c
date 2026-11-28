#include <assert.h>
#include <stdio.h>

#include "chime_schedule.h"

int main(void)
{
    const time_t midnight = 1704038400; // 2024-01-01 00:00 UTC+08:00
    assert(chime_local_hour(0) == -1);
    for (unsigned hour = 0; hour < 24; ++hour) {
        assert(chime_local_hour(midnight + hour * 3600) == (int)hour);
        assert(chime_hour_enabled(UI_CHIME_VOICE, hour));
        assert(!chime_hour_enabled(UI_CHIME_OFF, hour));
        assert(chime_hour_enabled(UI_CHIME_BELL, hour) ==
               ((hour >= 8 && hour <= 12) || (hour >= 14 && hour <= 21)));
    }
    assert(!chime_hour_enabled(UI_CHIME_VOICE, 24));

    ChimeClock clock = {0};
    assert(!chime_clock_tick(&clock, 100));
    assert(!chime_clock_tick(&clock, midnight)); // First sync at the hour.
    assert(!chime_clock_tick(&clock, midnight + 3599));
    assert(chime_clock_tick(&clock, midnight + 3600) == midnight + 3600);
    assert(!chime_clock_tick(&clock, midnight + 3600));
    assert(!chime_clock_tick(&clock, midnight + 3599)); // Clock moved back.
    assert(!chime_clock_tick(&clock, midnight + 3600));

    assert(!chime_clock_tick(&clock, midnight + 7199));
    assert(chime_clock_tick(&clock, midnight + 7202) == midnight + 7200);
    assert(!chime_clock_tick(&clock, midnight + 10800)); // Large jump.
    assert(!chime_clock_tick(&clock, midnight + 14399));
    assert(!chime_clock_tick(&clock, midnight + 14403)); // Missed top of hour.
    assert(!chime_clock_tick(&clock, midnight + 86399));
    assert(chime_clock_tick(&clock, midnight + 86400) == midnight + 86400);
    puts("JC-02 hourly chime schedule passed.");
    return 0;
}
