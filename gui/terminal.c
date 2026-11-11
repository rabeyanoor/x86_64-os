#include <gui/terminal.h>
#include <gui/window_manager.h>
#include <drivers/tty.h>
#include <mm/heap.h>
#include <lib/string.h>

struct term {
    int cols, rows;
    int cx, cy;
    char *cells;
};

static struct term *main_term;

static void term_scroll(struct term *t) {
    memmove(t->cells, t->cells + t->cols, (t->rows - 1) * t->cols);
    memset(t->cells + (t->rows - 1) * t->cols, ' ', t->cols);
    t->cy = t->rows - 1;
}

static void term_put(struct term *t, char c) {
    switch (c) {
    case '\f':
        memset(t->cells, ' ', t->cols * t->rows);
        t->cx = t->cy = 0;
        return;
    case '\n':
        t->cx = 0;
        t->cy++;
        break;
    case '\r':
        t->cx = 0;
        break;
    case '\t':
        t->cx = (t->cx + 4) & ~3;
        break;
    case '\b':
        if (t->cx > 0) {
            t->cx--;
            t->cells[t->cy * t->cols + t->cx] = ' ';
        }
        return;
    default:
        t->cells[t->cy * t->cols + t->cx] = c;
        t->cx++;
    }
    if (t->cx >= t->cols) {
        t->cx = 0;
        t->cy++;
    }
    if (t->cy >= t->rows)
        term_scroll(t);
}

static void term_draw(struct window *w, struct surface *s, int x, int y) {
    struct term *t = w->data;
    gfx_fill(s, x, y, w->w, w->h, rgb(18, 22, 30));
    for (int r = 0; r < t->rows; r++)
        for (int c = 0; c < t->cols; c++) {
            char ch = t->cells[r * t->cols + c];
            if (ch != ' ')
                gfx_char(s, x + 4 + c * 8, y + 4 + r * 16, ch, rgb(210, 225, 210));
        }
    gfx_fill(s, x + 4 + t->cx * 8, y + 4 + t->cy * 16 + 13, 8, 2, rgb(120, 220, 120));
}

static void term_key(struct window *w, int key) {
    (void)w;
    if (key < 0x80)
        tty_input((char)key);
}

static void term_resize(struct window *w) {
    struct term *t = w->data;
    int cols = (w->w - 8) / 8, rows = (w->h - 8) / 16;
    if (cols < 1 || rows < 1 || (cols == t->cols && rows == t->rows))
        return;
    char *cells = kmalloc(cols * rows);
    if (!cells)
        return;
    memset(cells, ' ', cols * rows);
    int keep = t->cy + 1 < rows ? t->cy + 1 : rows;
    int first = t->cy + 1 - keep;
    int width = cols < t->cols ? cols : t->cols;
    for (int r = 0; r < keep; r++)
        memcpy(cells + r * cols, t->cells + (first + r) * t->cols, width);
    kfree(t->cells);
    t->cells = cells;
    t->cols = cols;
    t->rows = rows;
    t->cy = keep - 1;
    if (t->cx >= cols)
        t->cx = cols - 1;
}

struct window *term_create(int x, int y, int cols, int rows) {
    struct term *t = kzalloc(sizeof *t);
    t->cols = cols;
    t->rows = rows;
    t->cells = kmalloc(cols * rows);
    memset(t->cells, ' ', cols * rows);
    struct window *w = wm_create("Terminal", x, y, cols * 8 + 8, rows * 16 + 8);
    w->data = t;
    w->draw = term_draw;
    w->key = term_key;
    w->resize = term_resize;
    main_term = t;
    return w;
}

void term_console_putc(char c) {
    if (!main_term)
        return;
    wm_lock();
    term_put(main_term, c);
    wm_dirty();
    wm_unlock();
}
