#pragma once

#include <stdint.h>

#define PIT_HZ 1000

void pit_init(void);
void pit_count(void);
void pit_wait(int ticks);
void timer_use_tsc(void);
uint64_t pit_ticks(void);
uint64_t uptime_ms(void);
