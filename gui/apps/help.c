#include <gui/apps.h>
#include <gui/window_manager.h>
#include <gui/ui.h>
#include <drivers/serial.h>
#include <drivers/input.h>
#include <lib/printf.h>
#include <lib/string.h>

#define SIDE_W 190

struct topic {
    const char *title;
    const char *const *lines;
};

static const char *const start_lines[] = {
    "Open the application menu with the star in the top",
    "left corner or in the dock, then type to search.",
    "",
    "Double-click a desktop icon to open an app.",
    "Click a dock icon to show or hide its window.",
    "Your files are in the Files app under Home.",
    "",
    "The panel on the right of the desktop shows the",
    "time, CPU, memory and disk use, with quick actions.",
    0,
};

static const char *const keys_lines[] = {
    "F2 - F5     switch to workspace 1 - 4",
    "F6          show all workspaces",
    "F7          snap the window to the left half",
    "F8          snap the window to the right half",
    "F9          maximise or restore the window",
    "F10         arrange all windows in a grid",
    "Esc         close the menu or the overview",
    "Print       save a screenshot to Pictures",
    "",
    "Drag a window to the left or right screen edge to",
    "snap it, or to the top bar to maximise it. Drag it",
    "onto 1 - 4 in the top bar to move it to a workspace.",
    "Double-click a title bar to maximise it.",
    0,
};

static const char *const install_lines[] = {
    "1. Start the computer from the x86_64-os USB stick.",
    "2. Choose Install x86_64-os in the boot menu, or",
    "   open Install from the live desktop.",
    "3. Pick a language, a keyboard and check the network.",
    "4. Select the disk. Everything on it is erased, so",
    "   copy your files somewhere safe first.",
    "5. Create your account and confirm the summary.",
    "6. Restart and remove the USB stick.",
    "",
    "The installed system starts with UEFI.",
    0,
};

static const char *const software_lines[] = {
    "Software installs and removes native packages.",
    "Updates checks the repository for newer versions.",
    "",
    "In the Terminal the same is done with xpm:",
    "  xpm search <word>     find packages",
    "  xpm install <name>    install a package",
    "  xpm remove <name>     remove a package",
    "  xpm update            list available updates",
    "  xpm upgrade           install all updates",
    "  xpm verify <name>     check the package files",
    "  xpm rollback <name>   return to the version before",
    0,
};

static const char *const recovery_lines[] = {
    "If x86_64-os does not start, choose Recovery Tools",
    "or Safe Mode in the boot menu.",
    "",
    "Recovery can check the file system, repair the",
    "boot loader of an installed disk, roll back package",
    "upgrades, save the system log and open a shell.",
    "",
    "Your files are never deleted by recovery tools.",
    0,
};

static const char *const privacy_lines[] = {
    "Security & Privacy shows which protections are on.",
    "",
    "The firewall blocks incoming connections and ping",
    "while outgoing connections keep working.",
    "",
    "Passwords are stored salted and hashed in",
    "/etc/shadow, readable only by the administrator.",
    "Apps run as the signed-in user, never as root.",
    0,
};

static const char *const hardware_lines[] = {
    "All CPU cores are used: programs are spread over",
    "them. The cores command in the Terminal shows how",
    "busy each core is.",
    "",
    "USB keyboards and mice work on USB 1, 2 and 3 ports.",
    "",
    "Sound plays through Intel HD Audio. Change the",
    "volume in Settings > Sound or play a file with",
    "  play <file.wav>        play a WAV file",
    "  play --tone 440 500    play a test tone",
    0,
};

static const char *const linux_lines[] = {
    "Static Linux x86_64 programs run without changes,",
    "for example BusyBox or programs built with musl.",
    "Copy the program to /disk and start it from the",
    "Terminal:",
    "  /disk/busybox ls -l    list files with BusyBox",
    "",
    "Programs that need shared libraries, threads or",
    "the Linux graphics stack are not supported yet.",
    0,
};

static const struct topic topics[] = {
    { "Getting Started", start_lines },
    { "Keyboard & Windows", keys_lines },
    { "Installing", install_lines },
    { "Software & Updates", software_lines },
    { "Recovery", recovery_lines },
    { "Security & Privacy", privacy_lines },
    { "Hardware", hardware_lines },
    { "Linux Programs", linux_lines },
};
#define TOPICS (int)(sizeof topics / sizeof *topics)

static int current;

static int aligned(const char *line) {
    for (; line[0] && line[1] && line[2]; line++)
        if (line[0] == ' ' && line[1] == ' ' && line[2] == ' ')
            return 1;
    return 0;
}

static void help_draw(struct window *w, struct surface *s, int x, int y) {
    ui_background(s, x, y, w->w, w->h);
    ui_sidebar(s, x, y, SIDE_W, w->h);
    gfx_text(s, x + 16, y + 14, "Help Center", UI_TEXT);
    static const uint32_t dots[] = { 0x5AA6FF, 0xA06EE6, 0x4FC98A, 0xF0B43C, 0xE6505A, 0x5AB4F0 };
    for (int i = 0; i < TOPICS; i++)
        ui_side_item(s, x, y + 44 + i * 32, SIDE_W, topics[i].title, dots[i % 6], i == current);
    int px = x + SIDE_W + 24, pw = w->w - SIDE_W - 48;
    ui_section(s, px, y + 18, pw, topics[current].title);
    for (int i = 0; topics[current].lines[i]; i++)
        if (aligned(topics[current].lines[i]))
            gfx_mono(s, px, y + 56 + i * 20, topics[current].lines[i], UI_TEXT);
        else
            ui_text_fit(s, px, y + 56 + i * 20, pw, topics[current].lines[i], UI_TEXT);
}

static void help_click(struct window *w, int x, int y) {
    (void)w;
    for (int i = 0; i < TOPICS; i++)
        if (x < SIDE_W && ui_hit(x, y, 0, 44 + i * 32, SIDE_W, 30)) {
            current = i;
            char line[64];
            ksnprintf(line, sizeof line, "help: %s\n", topics[i].title);
            serial_write(line);
        }
}

static void help_key(struct window *w, int key) {
    (void)w;
    if (key == KEY_UP && current > 0)
        current--;
    if (key == KEY_DOWN && current < TOPICS - 1)
        current++;
    wm_dirty();
}

struct window *help_create(int x, int y) {
    struct window *w = wm_create("Help", x, y, 620, 340);
    w->draw = help_draw;
    w->click = help_click;
    w->key = help_key;
    w->resizable = 0;
    return w;
}
