#include <gui.h>

#define MAX 16384
#define BAR 30

static char text[MAX];
static int len, cursor, scroll, dirty;
static char path[128];
static char status[80];

static void load(void) {
    len = cursor = scroll = 0;
    int fd = open(path, O_READ);
    if (fd < 0) {
        snprintf(status, sizeof status, "New file");
        return;
    }
    int64_t n = read(fd, text, MAX - 1);
    close(fd);
    len = n > 0 ? (int)n : 0;
    dirty = 0;
    snprintf(status, sizeof status, "Opened %d bytes", len);
}

static void save(void) {
    int fd = open(path, O_CREATE | O_TRUNC);
    if (fd < 0 || write(fd, text, len) != len) {
        snprintf(status, sizeof status, "Save failed: %s", strerror(errno));
        if (fd >= 0)
            close(fd);
        return;
    }
    close(fd);
    dirty = 0;
    snprintf(status, sizeof status, "Saved %d bytes", len);
    char note[60];
    snprintf(note, sizeof note, "Saved %s", path);
    gui_notify(note);
}

static void line_col(int pos, int *line, int *col) {
    *line = *col = 0;
    for (int i = 0; i < pos; i++) {
        if (text[i] == '\n') {
            (*line)++;
            *col = 0;
        } else {
            (*col)++;
        }
    }
}

static int pos_of(int line, int col) {
    int l = 0, i = 0;
    while (i < len && l < line) {
        if (text[i++] == '\n')
            l++;
    }
    while (i < len && col > 0 && text[i] != '\n') {
        i++;
        col--;
    }
    return i;
}

static void draw(struct canvas *c) {
    gui_fill(c, 0, 0, c->w, c->h, RGB(255, 255, 255));
    gui_fill(c, 0, 0, c->w, BAR, RGB(225, 230, 238));
    gui_button(c, 4, 4, 56, 22, "Save", RGB(200, 225, 200));
    gui_button(c, 64, 4, 64, 22, "Reload", RGB(240, 242, 246));
    char title[160];
    snprintf(title, sizeof title, "%s%s", path, dirty ? " *" : "");
    gui_text(c, 136, 7, title, RGB(30, 40, 60));
    gui_text(c, c->w - 8 * 13 - 6, 7, "Ctrl+S saves", RGB(110, 120, 140));
    int rows = (c->h - BAR - 26) / 16, cols = (c->w - 16) / 8;
    int cl, cc;
    line_col(cursor, &cl, &cc);
    if (cl < scroll)
        scroll = cl;
    if (cl >= scroll + rows)
        scroll = cl - rows + 1;
    int line = 0, col = 0;
    for (int i = 0; i <= len; i++) {
        int row = line - scroll;
        if (i == cursor && row >= 0 && row < rows)
            gui_fill(c, 8 + col * 8, BAR + 4 + row * 16, 2, 16, RGB(40, 90, 200));
        if (i == len)
            break;
        if (text[i] == '\n') {
            line++;
            col = 0;
            continue;
        }
        if (row >= 0 && row < rows && col < cols)
            gui_char(c, 8 + col * 8, BAR + 4 + row * 16, text[i], RGB(20, 25, 35));
        col++;
    }
    gui_fill(c, 0, c->h - 22, c->w, 22, RGB(225, 230, 238));
    char info[120];
    snprintf(info, sizeof info, "Line %d, Col %d   %s", cl + 1, cc + 1, status);
    gui_text(c, 6, c->h - 19, info, RGB(60, 70, 90));
}

static void insert(char ch) {
    if (len >= MAX - 1)
        return;
    memmove(text + cursor + 1, text + cursor, len - cursor);
    text[cursor++] = ch;
    len++;
    dirty = 1;
}

static void key(int k) {
    int line, col;
    line_col(cursor, &line, &col);
    if (k == GK_LEFT && cursor > 0)
        cursor--;
    else if (k == GK_RIGHT && cursor < len)
        cursor++;
    else if (k == GK_UP && line > 0)
        cursor = pos_of(line - 1, col);
    else if (k == GK_DOWN)
        cursor = pos_of(line + 1, col);
    else if (k == '\b' && cursor > 0) {
        memmove(text + cursor - 1, text + cursor, len - cursor);
        cursor--;
        len--;
        dirty = 1;
    } else if (k == '\n' || k == '\t' || (k >= 32 && k < 127)) {
        if (k == '\t')
            for (int i = 0; i < 4; i++)
                insert(' ');
        else
            insert((char)k);
    }
}

int main(int argc, char **argv) {
    struct passwd pw;
    if (argc > 1)
        snprintf(path, sizeof path, "%s", argv[1]);
    else if (getpwuid(geteuid(), &pw) == 0)
        snprintf(path, sizeof path, "%s/Documents/notes.txt", pw.home);
    else
        snprintf(path, sizeof path, "/tmp/notes.txt");
    struct canvas c;
    int win = gui_window("Text Editor", 520, 340, &c);
    if (win < 0) {
        printf("editor: %s (start it from the desktop)\n", strerror(errno));
        return 1;
    }
    load();
    for (;;) {
        draw(&c);
        gui_present(win, &c);
        struct gui_event ev;
        if (gui_event(win, &ev, 60000) <= 0)
            continue;
        for (;;) {
        if (ev.type == GUI_CLOSE)
            return 0;
        if (ev.type == GUI_RESIZE)
            gui_resize(&c, ev.w, ev.h);
        else if (ev.type == GUI_KEY && ev.key == 19)
            save();
        else if (ev.type == GUI_KEY && ev.key == 18)
            load();
        else if (ev.type == GUI_KEY)
            key(ev.key);
        else if (ev.type == GUI_MOUSE) {
            if (gui_inside(ev.x, ev.y, 4, 4, 56, 22))
                save();
            else if (gui_inside(ev.x, ev.y, 64, 4, 64, 22))
                load();
            else if (ev.y > BAR)
                cursor = pos_of(scroll + (ev.y - BAR - 4) / 16, (ev.x - 8 + 4) / 8);
        }
        if (gui_event(win, &ev, 0) <= 0)
            break;
        }
    }
}
