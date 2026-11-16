#pragma once

#include <stdint.h>

volatile void *mmio_map(uint64_t phys, uint64_t size);
