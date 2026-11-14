#pragma once

#include <stdint.h>

int64_t futex_wait(uint64_t uaddr, uint32_t val, uint64_t timeout_ms);
int64_t futex_wake(uint64_t uaddr, uint64_t count);
