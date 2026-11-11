#pragma once

#include <stdint.h>

struct settings {
    char hostname[32];
    int theme;
    int tz_minutes;
    int policy;
    int quantum_ms;
};

extern struct settings settings;

void settings_load(void);
int settings_save(void);
void settings_apply(void);
uint32_t theme_color(int which);
const char *theme_name(int theme);
#define THEMES 4
