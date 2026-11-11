#include <gui/launcher.h>
#include <gui/window_manager.h>
#include <gui/notification.h>
#include <process/process.h>
#include <lib/string.h>

#define MAX_APPS 16

static struct app apps[MAX_APPS];
static int count;

static struct app *add(const char *name, const char *icon) {
    if (count >= MAX_APPS)
        return 0;
    struct app *a = &apps[count++];
    memset(a, 0, sizeof *a);
    a->name = name;
    a->icon = icon;
    return a;
}

void app_register_window(const char *name, const char *icon, struct window *w) {
    struct app *a = add(name, icon);
    if (a)
        a->window = w;
}

void app_register_program(const char *name, const char *icon, const char *path) {
    struct app *a = add(name, icon);
    if (a)
        a->program = path;
}

void app_register_action(const char *name, const char *icon, void (*action)(void)) {
    struct app *a = add(name, icon);
    if (a)
        a->action = action;
}

int app_count(void) {
    return count;
}

const struct app *app_get(int index) {
    return index >= 0 && index < count ? &apps[index] : 0;
}

int app_find(const char *name) {
    for (int i = 0; i < count; i++)
        if (strcmp(apps[i].name, name) == 0)
            return i;
    return -1;
}

void app_launch(int index) {
    const struct app *a = app_get(index);
    if (!a)
        return;
    if (a->window) {
        wm_show(a->window);
    } else if (a->action) {
        a->action();
    } else if (a->program) {
        const char *base = a->program;
        for (const char *p = a->program; *p; p++)
            if (*p == '/')
                base = p + 1;
        const char *argv[] = { base };
        if (process_spawn_as(a->program, 1, argv, UID_USER, "/home/user") < 0)
            notify("Could not start %s", a->name);
    }
}
