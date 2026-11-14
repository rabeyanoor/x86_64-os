#pragma once

#include <stdint.h>

struct memtest_result {
    uint64_t pages;
    uint64_t errors;
};

void memtest_run(struct memtest_result *out);
