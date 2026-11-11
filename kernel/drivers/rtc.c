#include <drivers/rtc.h>
#include <arch/io.h>
#include <drivers/timer.h>

static uint8_t cmos(uint8_t reg) {
    outb(0x70, reg);
    return inb(0x71);
}

static int bcd(uint8_t v, int binary) {
    return binary ? v : (v & 0x0F) + (v >> 4) * 10;
}

void rtc_read(struct rtc_time *t) {
    uint64_t flags = irq_save();
    while (cmos(0x0A) & 0x80)
        ;
    uint8_t sec = cmos(0x00), min = cmos(0x02), hour = cmos(0x04);
    uint8_t day = cmos(0x07), month = cmos(0x08), year = cmos(0x09);
    uint8_t b = cmos(0x0B);
    irq_restore(flags);

    int binary = b & 0x04;
    int pm = hour & 0x80;
    t->second = bcd(sec, binary);
    t->minute = bcd(min, binary);
    t->hour = bcd(hour & 0x7F, binary);
    if (!(b & 0x02) && pm)
        t->hour = (t->hour % 12) + 12;
    t->day = bcd(day, binary);
    t->month = bcd(month, binary);
    t->year = 2000 + bcd(year, binary);
}

static int days_in(int month, int year) {
    static const int d[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return month == 2 && leap ? 29 : d[month - 1];
}

void rtc_local(struct rtc_time *t) {
    rtc_read(t);
    int m = t->hour * 60 + t->minute + TZ_OFFSET_MINUTES;
    if (m >= 24 * 60) {
        m -= 24 * 60;
        if (++t->day > days_in(t->month, t->year)) {
            t->day = 1;
            if (++t->month > 12) {
                t->month = 1;
                t->year++;
            }
        }
    } else if (m < 0) {
        m += 24 * 60;
        if (--t->day < 1) {
            if (--t->month < 1) {
                t->month = 12;
                t->year--;
            }
            t->day = days_in(t->month, t->year);
        }
    }
    t->hour = m / 60;
    t->minute = m % 60;
}

uint32_t time_from_date(int year, int month, int day, int hour, int minute, int second) {
    uint64_t days = 0;
    for (int y = 1970; y < year; y++)
        days += ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0) ? 366 : 365;
    for (int m = 1; m < month; m++)
        days += days_in(m, year);
    days += day - 1;
    return (uint32_t)(days * 86400 + hour * 3600 + minute * 60 + second);
}

static uint32_t boot_time;

uint32_t time_now(void) {
    if (!boot_time) {
        struct rtc_time t;
        rtc_read(&t);
        boot_time = time_from_date(t.year, t.month, t.day, t.hour, t.minute, t.second)
                  - (uint32_t)(uptime_ms() / 1000);
    }
    return boot_time + (uint32_t)(uptime_ms() / 1000);
}
