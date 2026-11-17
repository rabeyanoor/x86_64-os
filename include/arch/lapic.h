#pragma once

#include <stdint.h>

void lapic_init(void);
void lapic_enable(void);
uint32_t lapic_id(void);
void lapic_eoi(void);
void lapic_timer_start(uint32_t count);
uint32_t lapic_timer_calibrate(void (*wait_ms)(int ms), int ms);
void lapic_send_ipi(uint32_t apic_id, uint8_t vector);
