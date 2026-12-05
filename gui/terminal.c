#include <gui/terminal.h>
#include <gui/window_manager.h>
#include <drivers/tty.h>
#include <drivers/input.h>
#include <mm/heap.h>
#include <lib/string.h>
#include <lib/printf.h>

#define SCROLLBACK 1000
#define DEFAULT 255
#define CELL_W 8
#define CELL_H 16
#define PAD 6
#define MAX_PARAMS 8

struct cell {
    char ch;
    uint8_t fg, bg, bold;
};

struct term {
    int cols, rows, lines;
    int base, filled, view;
    int cx, cy, saved_x, saved_y;
    uint8_t fg, bg, bold, hidden;
    int state, nparams, priv;
    int params[MAX_PARAMS];
    struct cell *cells;
};

enum { NORMAL, ESCAPE, CSI, OSC };

static struct term *main_term;

static const uint32_t base16[16] = {
    0x1C2130, 0xE2546A, 0x4FC98A, 0xF0B43C, 0x4C8DF6, 0xB07EE8, 0x4CC3D9, 0xC8D0E0,
    0x5A647A, 0xFF7A8C, 0x7FE0AA, 0xFFD27A, 0x7AAAFF, 0xD0A6FF, 0x8CE0F0, 0xFFFFFF,
};

#define TERM_BG 0x0F131C
#define TERM_FG 0xD6DEEB

static uint32_t color(uint8_t index, int bold, int foreground) {
    if (index == DEFAULT)
        return foreground ? (bold ? 0xFFFFFF : TERM_FG) : TERM_BG;
    if (index < 16)
        return base16[index < 8 && bold && foreground ? index + 8 : index];
    if (index < 232) {
        int i = index - 16;
        static const uint8_t level[6] = { 0, 95, 135, 175, 215, 255 };
        return (uint32_t)level[i / 36] << 16 | (uint32_t)level[i / 6 % 6] << 8 | level[i % 6];
    }
    uint32_t g = 8 + (uint32_t)(index - 232) * 10;
    return g << 16 | g << 8 | g;
}

static struct cell *row(struct term *t, int screen_row) {
    int at = (t->base + screen_row) % t->lines;
    return &t->cells[(uint64_t)at * (uint64_t)t->cols];
}

static void clear_cells(struct term *t, struct cell *c, int n) {
    for (int i = 0; i < n; i++)
        c[i] = (struct cell){ ' ', DEFAULT, t->bg, 0 };
}

static void scroll_up(struct term *t) {
    t->base = (t->base + 1) % t->lines;
    if (t->filled < t->lines - t->rows)
        t->filled++;
    clear_cells(t, row(t, t->rows - 1), t->cols);
    if (t->view)
        t->view = t->view < t->filled ? t->view + 1 : t->filled;
}

static void clear_screen(struct term *t) {
    for (int r = 0; r < t->rows; r++)
        clear_cells(t, row(t, r), t->cols);
    t->cx = t->cy = 0;
}

static void newline(struct term *t) {
    t->cy++;
    if (t->cy >= t->rows) {
        scroll_up(t);
        t->cy = t->rows - 1;
    }
}

static void sgr(struct term *t) {
    if (t->nparams == 0)
        t->params[t->nparams++] = 0;
    for (int i = 0; i < t->nparams; i++) {
        int p = t->params[i];
        if (p == 0) {
            t->fg = t->bg = DEFAULT;
            t->bold = t->hidden = 0;
        } else if (p == 1) {
            t->bold = 1;
        } else if (p == 22) {
            t->bold = 0;
        } else if (p == 8) {
            t->hidden = 1;
        } else if (p == 28) {
            t->hidden = 0;
        } else if (p >= 30 && p <= 37) {
            t->fg = (uint8_t)(p - 30);
        } else if (p == 39) {
            t->fg = DEFAULT;
        } else if (p >= 40 && p <= 47) {
            t->bg = (uint8_t)(p - 40);
        } else if (p == 49) {
            t->bg = DEFAULT;
        } else if (p >= 90 && p <= 97) {
            t->fg = (uint8_t)(p - 90 + 8);
        } else if (p >= 100 && p <= 107) {
            t->bg = (uint8_t)(p - 100 + 8);
        } else if ((p == 38 || p == 48) && i + 2 < t->nparams && t->params[i + 1] == 5) {
            uint8_t v = (uint8_t)(t->params[i + 2] > 254 ? 254 : t->params[i + 2]);
            if (p == 38)
                t->fg = v;
            else
                t->bg = v;
            i += 2;
        } else if ((p == 38 || p == 48) && i + 4 < t->nparams && t->params[i + 1] == 2) {
            int r = t->params[i + 2] * 5 / 255, g = t->params[i + 3] * 5 / 255, b = t->params[i + 4] * 5 / 255;
            uint8_t v = (uint8_t)(16 + r * 36 + g * 6 + b);
            if (p == 38)
                t->fg = v;
            else
                t->bg = v;
            i += 4;
        }
    }
}

static int param(struct term *t, int i, int fallback) {
    return i < t->nparams && t->params[i] > 0 ? t->params[i] : fallback;
}

static void clamp(struct term *t) {
    if (t->cx < 0) t->cx = 0;
    if (t->cy < 0) t->cy = 0;
    if (t->cx >= t->cols) t->cx = t->cols - 1;
    if (t->cy >= t->rows) t->cy = t->rows - 1;
}

static void csi(struct term *t, char final) {
    struct cell *line = row(t, t->cy);
    switch (final) {
    case 'm': sgr(t); break;
    case 'A': t->cy -= param(t, 0, 1); break;
    case 'B': t->cy += param(t, 0, 1); break;
    case 'C': t->cx += param(t, 0, 1); break;
    case 'D': t->cx -= param(t, 0, 1); break;
    case 'G': t->cx = param(t, 0, 1) - 1; break;
    case 'd': t->cy = param(t, 0, 1) - 1; break;
    case 'H':
    case 'f':
        t->cy = param(t, 0, 1) - 1;
        t->cx = param(t, 1, 1) - 1;
        break;
    case 'K': {
        int mode = param(t, 0, 0);
        int from = mode == 0 ? t->cx : 0, to = mode == 1 ? t->cx + 1 : t->cols;
        if (to > t->cols)
            to = t->cols;
        clear_cells(t, line + from, to - from);
        break;
    }
    case 'J': {
        int mode = param(t, 0, 0);
        if (mode == 2 || mode == 3) {
            int x = t->cx, y = t->cy;
            clear_screen(t);
            t->cx = x;
            t->cy = y;
        } else if (mode == 0) {
            clear_cells(t, line + t->cx, t->cols - t->cx);
            for (int r = t->cy + 1; r < t->rows; r++)
                clear_cells(t, row(t, r), t->cols);
        } else {
            for (int r = 0; r < t->cy; r++)
                clear_cells(t, row(t, r), t->cols);
            clear_cells(t, line, t->cx + 1 < t->cols ? t->cx + 1 : t->cols);
        }
        break;
    }
    case 'P': {
        int n = param(t, 0, 1);
        if (n > t->cols - t->cx)
            n = t->cols - t->cx;
        memmove(line + t->cx, line + t->cx + n, sizeof *line * (uint64_t)(t->cols - t->cx - n));
        clear_cells(t, line + t->cols - n, n);
        break;
    }
    case '@': {
        int n = param(t, 0, 1);
        if (n > t->cols - t->cx)
            n = t->cols - t->cx;
        memmove(line + t->cx + n, line + t->cx, sizeof *line * (uint64_t)(t->cols - t->cx - n));
        clear_cells(t, line + t->cx, n);
        break;
    }
    case 's':
        t->saved_x = t->cx;
        t->saved_y = t->cy;
        break;
    case 'u':
        t->cx = t->saved_x;
        t->cy = t->saved_y;
        break;
    }
    clamp(t);
}

static void term_put(struct term *t, char c) {
    unsigned char u = (unsigned char)c;
    if (t->state == ESCAPE) {
        if (c == '[') {
            t->state = CSI;
            t->nparams = 0;
            t->priv = 0;
            memset(t->params, 0, sizeof t->params);
        } else if (c == ']') {
            t->state = OSC;
        } else {
            if (c == 'c') {
                t->fg = t->bg = DEFAULT;
                t->bold = 0;
                clear_screen(t);
            }
            t->state = NORMAL;
        }
        return;
    }
    if (t->state == CSI) {
        if (c >= '0' && c <= '9') {
            if (t->nparams == 0)
                t->nparams = 1;
            int *p = &t->params[t->nparams - 1];
            if (*p < 10000)
                *p = *p * 10 + (c - '0');
        } else if (c == ';') {
            if (t->nparams == 0)
                t->nparams = 1;
            if (t->nparams < MAX_PARAMS)
                t->params[t->nparams++] = 0;
        } else if (c == '?' || c == '>' || c == '=') {
            t->priv = 1;
        } else if (u >= 0x40 && u <= 0x7E) {
            if (!t->priv)
                csi(t, c);
            t->state = NORMAL;
        }
        return;
    }
    if (t->state == OSC) {
        if (c == 7 || c == 0x1B)
            t->state = NORMAL;
        return;
    }
    switch (c) {
    case 0x1B:
        t->state = ESCAPE;
        return;
    case '\f':
        clear_screen(t);
        return;
    case '\n':
        t->cx = 0;
        newline(t);
        return;
    case '\r':
        t->cx = 0;
        return;
    case '\t':
        t->cx = (t->cx + 8) & ~7;
        if (t->cx >= t->cols)
            t->cx = t->cols - 1;
        return;
    case '\b':
        if (t->cx > 0) {
            t->cx--;
            clear_cells(t, row(t, t->cy) + t->cx, 1);
        }
        return;
    case 7:
        return;
    }
    if (u < 32)
        return;
    if (t->cx >= t->cols) {
        t->cx = 0;
        newline(t);
    }
    row(t, t->cy)[t->cx] = (struct cell){ t->hidden ? ' ' : c, t->fg, t->bg, t->bold };
    t->cx++;
}

static void term_draw(struct window *w, struct surface *s, int x, int y) {
    struct term *t = w->data;
    gfx_fill(s, x, y, w->w, w->h, TERM_BG);
    for (int r = 0; r < t->rows; r++) {
        int at = r - t->view;
        int index = (t->base + at + t->lines) % t->lines;
        const struct cell *line = &t->cells[(uint64_t)index * (uint64_t)t->cols];
        int py = y + PAD + r * CELL_H;
        for (int c = 0; c < t->cols; c++) {
            const struct cell *cell = &line[c];
            int px = x + PAD + c * CELL_W;
            if (cell->bg != DEFAULT)
                gfx_fill(s, px, py, CELL_W, CELL_H, color(cell->bg, 0, 0));
            if (cell->ch != ' ')
                gfx_char(s, px, py, cell->ch, color(cell->fg, cell->bold, 1));
        }
    }
    if (t->view == 0) {
        int px = x + PAD + t->cx * CELL_W, py = y + PAD + t->cy * CELL_H;
        gfx_fill(s, px, py + CELL_H - 3, CELL_W, 3, 0x4FC98A);
    } else {
        char note[48];
        ksnprintf(note, sizeof note, " %d lines up - PgDn to return ", t->view);
        int nw = (int)strlen(note) * CELL_W;
        gfx_fill(s, x + w->w - nw - 8, y + 4, nw, CELL_H + 2, 0x2A3550);
        for (int i = 0; note[i]; i++)
            gfx_char(s, x + w->w - nw - 8 + i * CELL_W, y + 5, note[i], 0xFFD27A);
    }
}

static void scroll_view(struct term *t, int lines) {
    t->view += lines;
    if (t->view > t->filled)
        t->view = t->filled;
    if (t->view < 0)
        t->view = 0;
}

static void term_key(struct window *w, int key) {
    struct term *t = w->data;
    if (key == KEY_PGUP || key == KEY_PGDN) {
        wm_lock();
        scroll_view(t, key == KEY_PGUP ? t->rows / 2 : -(t->rows / 2));
        wm_dirty();
        wm_unlock();
        return;
    }
    if (t->view) {
        wm_lock();
        t->view = 0;
        wm_dirty();
        wm_unlock();
    }
    if (key < 0x80)
        tty_input((char)key);
    else
        tty_key(key);
}

static void term_scroll(struct window *w, int delta) {
    struct term *t = w->data;
    wm_lock();
    scroll_view(t, delta * 3);
    wm_dirty();
    wm_unlock();
}

static int alloc_cells(struct term *t, int cols, int rows) {
    int lines = rows + SCROLLBACK;
    struct cell *cells = kmalloc(sizeof *cells * (uint64_t)cols * (uint64_t)lines);
    if (!cells)
        return -1;
    struct term old = *t;
    t->cells = cells;
    t->cols = cols;
    t->rows = rows;
    t->lines = lines;
    t->base = 0;
    for (int i = 0; i < lines; i++)
        clear_cells(t, &cells[(uint64_t)i * (uint64_t)cols], cols);
    if (!old.cells)
        return 0;
    int used = old.filled + old.cy + 1;
    int keep = used < lines ? used : lines;
    int width = cols < old.cols ? cols : old.cols;
    for (int i = 0; i < keep; i++) {
        int src = (old.base + old.cy + 1 - keep + i + old.lines) % old.lines;
        memcpy(&cells[(uint64_t)i * (uint64_t)cols], &old.cells[(uint64_t)src * (uint64_t)old.cols],
               sizeof *cells * (uint64_t)width);
    }
    int cy = keep - 1;
    t->filled = 0;
    if (cy >= rows) {
        t->base = cy - rows + 1;
        t->filled = t->base;
        cy = rows - 1;
    }
    t->cy = cy;
    t->view = 0;
    if (t->cx >= cols)
        t->cx = cols - 1;
    kfree(old.cells);
    return 0;
}

static void term_resize(struct window *w) {
    struct term *t = w->data;
    int cols = (w->w - 2 * PAD) / CELL_W, rows = (w->h - 2 * PAD) / CELL_H;
    if (cols < 10 || rows < 3 || (cols == t->cols && rows == t->rows))
        return;
    alloc_cells(t, cols, rows);
}

struct window *term_create(int x, int y, int cols, int rows) {
    struct term *t = kzalloc(sizeof *t);
    t->fg = t->bg = DEFAULT;
    alloc_cells(t, cols, rows);
    struct window *w = wm_create("Terminal", x, y, cols * CELL_W + 2 * PAD, rows * CELL_H + 2 * PAD);
    w->data = t;
    w->draw = term_draw;
    w->key = term_key;
    w->scroll = term_scroll;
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
