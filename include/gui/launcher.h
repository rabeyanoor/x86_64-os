#pragma once

#include <stdint.h>

struct window;

struct app {
    const char *name;
    const char *icon;
    struct window *window;
    const char *program;
    void (*action)(void);
};

void app_register_window(const char *name, const char *icon, struct window *w);
void app_register_program(const char *name, const char *icon, const char *path);
void app_register_action(const char *name, const char *icon, void (*action)(void));
int app_count(void);
const struct app *app_get(int index);
void app_launch(int index);
int app_find(const char *name);
