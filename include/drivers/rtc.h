#pragma once

#include <stdint.h>

struct rtc_time {
    int year, month, day, hour, minute, second;
};

#define TZ_OFFSET_MINUTES 360

void rtc_read(struct rtc_time *t);
void rtc_local(struct rtc_time *t);
