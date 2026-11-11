#include <gui/icons.h>
#include <lib/string.h>

const uint32_t *icon_find(const char *name) {
    for (int i = 0; icons[i].name; i++)
        if (strcmp(icons[i].name, name) == 0)
            return icons[i].px;
    return 0;
}
