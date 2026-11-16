#include <gui/apps.h>
#include <gui/window_manager.h>
#include <gui/image.h>
#include <gui/session.h>
#include <gui/taskbar.h>
#include <gui/notification.h>
#include <drivers/serial.h>
#include <fs/vfs.h>
#include <lib/printf.h>
#include <lib/string.h>

void screenshot_take(void) {
    wm_screenshot();
}

void screenshot_save(const uint32_t *px, int w, int h) {
    struct rtc_time t;
    int wd;
    clock_local(&t, &wd);
    char dir[PATH_MAX], path[PATH_MAX];
    ksnprintf(dir, sizeof dir, "%s/Pictures", session_home());
    struct dirent st;
    if (vfs_stat(dir, &st) || st.type != DT_DIR)
        vfs_mkdir(dir, session_uid());
    ksnprintf(path, sizeof path, "%s/Screenshot-%04d-%02d-%02d-%02d%02d%02d.bmp", dir, t.year, t.month, t.day, t.hour,
              t.minute, t.second);
    int r = image_save_bmp(path, px, w, h, session_uid());
    char line[PATH_MAX + 32];
    ksnprintf(line, sizeof line, r ? "screenshot: failed %s\n" : "screenshot: saved %s\n", path);
    serial_write(line);
    notify(r ? "Could not save the screenshot" : "Screenshot saved to Pictures");
}
