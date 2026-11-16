#include <gui/launcher.h>
#include <gui/window_manager.h>
#include <gui/notification.h>
#include <gui/session.h>
#include <process/process.h>
#include <lib/string.h>

#define MAX_APPS 32

static struct app apps[MAX_APPS];
static int count;

static const char *const category_names[CATEGORIES] = {
    "Accessories", "Development", "Internet", "System Tools", "Software", "Settings",
};

static struct app *add(const char *name, const char *icon, int category, int flags) {
    if (count >= MAX_APPS)
        return 0;
    struct app *a = &apps[count++];
    memset(a, 0, sizeof *a);
    a->name = name;
    a->icon = icon;
    a->category = category;
    a->flags = flags;
    return a;
}

void app_register_window(const char *name, const char *icon, struct window *w, int category, int flags) {
    struct app *a = add(name, icon, category, flags);
    if (a)
        a->window = w;
}

void app_register_action(const char *name, const char *icon, struct window *w, void (*action)(void), int category,
                         int flags) {
    struct app *a = add(name, icon, category, flags);
    if (a) {
        a->window = w;
        a->action = action;
    }
}

void app_register_program(const char *name, const char *icon, const char *path, int category, int flags) {
    struct app *a = add(name, icon, category, flags);
    if (a)
        a->program = path;
}

const char *app_category_name(int category) {
    return category >= 0 && category < CATEGORIES ? category_names[category] : "Other";
}

int app_find(const char *name) {
    for (int i = 0; i < count; i++)
        if (strcmp(apps[i].name, name) == 0)
            return i;
    return -1;
}

int app_open(const char *name) {
    int i = app_find(name);
    if (i >= 0)
        app_launch(i);
    return i;
}

int app_count(void) {
    return count;
}

const struct app *app_get(int index) {
    return index >= 0 && index < count ? &apps[index] : 0;
}

void app_launch(int index) {
    const struct app *a = app_get(index);
    if (!a)
        return;
    if (a->action) {
        a->action();
    } else if (a->window) {
        wm_show(a->window);
    } else if (a->program) {
        const char *base = a->program;
        for (const char *p = a->program; *p; p++)
            if (*p == '/')
                base = p + 1;
        const char *argv[] = { base };
        if (process_spawn_as(a->program, 1, argv, (int)session_uid(), session_home()) < 0)
            notify("Could not start %s", a->name);
    }
}
