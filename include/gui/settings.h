#pragma once

#include <stdint.h>

struct settings {
    char hostname[32];
    int theme;
    int tz_minutes;
    int policy;
    int quantum_ms;
    int mode;
    int large_pointer;
    int quiet;
    int firewall;
    int autoupdate;
    char language[16];
    char keyboard[16];
    int volume;
    int mute;
    int autologin;
};

extern struct settings settings;

void settings_load(void);
int settings_save(void);
void settings_apply(void);
uint32_t theme_color(int which);
const char *theme_name(int theme);
#define THEMES 4
#define MODES 3

enum { MODE_DARK, MODE_LIGHT, MODE_CONTRAST };

const char *mode_name(int mode);
