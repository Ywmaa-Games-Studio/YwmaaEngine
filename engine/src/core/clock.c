#include "clock.h"

#include "math/ysim_math.h"
#include "platform/platform.h"

void clock_update(native_clock* clock) {
    ysim_tick_guard_check("clock_update", "the fixed tick index or fixed_dt");
    if (clock->start_time != 0) {
        ysim_tick_guard_suspend();
        clock->elapsed = platform_get_absolute_time() - clock->start_time;
        ysim_tick_guard_resume();
    }
}

void clock_start(native_clock* clock) {
    ysim_tick_guard_check("clock_start", "the fixed tick index or fixed_dt");
    ysim_tick_guard_suspend();
    clock->start_time = platform_get_absolute_time();
    ysim_tick_guard_resume();
    clock->elapsed = 0;
}

void clock_stop(native_clock* clock) {
    clock->start_time = 0;
}
