#pragma once

#include <stdint.h>

struct acpi_info {
    int present;
    int revision;
    int cpus;
    int can_shutdown;
    int can_reset;
    char oem[7];
};

void acpi_init(void);
const struct acpi_info *acpi(void);
void acpi_shutdown(void);
void acpi_reset(void);
