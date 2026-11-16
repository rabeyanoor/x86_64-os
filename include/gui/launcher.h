#pragma once

#include <stdint.h>

struct window;

enum {
    CAT_ACCESSORIES, CAT_DEVELOPMENT, CAT_INTERNET, CAT_SYSTEM, CAT_SOFTWARE, CAT_SETTINGS, CATEGORIES,
};

#define APP_DOCK    1
#define APP_DESKTOP 2

struct app {
    const char *name;
    const char *icon;
    struct window *window;
    const char *program;
    void (*action)(void);
    int category;
    int flags;
};

void app_register_window(const char *name, const char *icon, struct window *w, int category, int flags);
void app_register_action(const char *name, const char *icon, struct window *w, void (*action)(void), int category,
                         int flags);
void app_register_program(const char *name, const char *icon, const char *path, int category, int flags);
int app_count(void);
const struct app *app_get(int index);
void app_launch(int index);
int app_find(const char *name);
int app_open(const char *name);
const char *app_category_name(int category);
