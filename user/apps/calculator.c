#include <gui.h>

#define W 236
#define H 260

static const char *keys[5][4] = {
    { "C", "<", "%", "/" },
    { "7", "8", "9", "*" },
    { "4", "5", "6", "-" },
    { "1", "2", "3", "+" },
    { "+/-", "0", ".", "=" },
};

static char display[32] = "0";
static double acc;
static char op;
static int fresh = 1;

static double value(void) {
    double v = 0, scale = 0;
    int neg = display[0] == '-';
    for (const char *p = display + neg; *p; p++) {
        if (*p == '.') {
            scale = 1;
            continue;
        }
        v = v * 10 + (*p - '0');
        if (scale)
            scale *= 10;
    }
    if (scale)
        v /= scale;
    return neg ? -v : v;
}

static void show(double v) {
    if (v != v || v > 1e15 || v < -1e15) {
        strcpy(display, "Error");
        return;
    }
    snprintf(display, sizeof display, "%.6f", v);
    char *dot = strchr(display, '.');
    if (dot) {
        char *end = display + strlen(display) - 1;
        while (end > dot && *end == '0')
            *end-- = 0;
        if (end == dot)
            *end = 0;
    }
    if (strcmp(display, "-0") == 0)
        strcpy(display, "0");
}

static void apply(void) {
    double v = value();
    switch (op) {
    case '+': acc += v; break;
    case '-': acc -= v; break;
    case '*': acc *= v; break;
    case '/':
        if (v == 0) {
            strcpy(display, "Error");
            op = 0;
            fresh = 1;
            return;
        }
        acc /= v;
        break;
    default: acc = v;
    }
    show(acc);
}

static void press(const char *k) {
    if (strcmp(display, "Error") == 0 && k[0] != 'C')
        return;
    if ((k[0] >= '0' && k[0] <= '9') || k[0] == '.') {
        if (fresh) {
            strcpy(display, k[0] == '.' ? "0" : "");
            fresh = 0;
        }
        if (k[0] == '.' && strchr(display, '.'))
            return;
        if (strlen(display) < 15)
            strcat(display, k);
    } else if (k[0] == 'C') {
        strcpy(display, "0");
        acc = 0;
        op = 0;
        fresh = 1;
    } else if (k[0] == '<') {
        int n = (int)strlen(display);
        if (!fresh && n > 1)
            display[n - 1] = 0;
        else
            strcpy(display, "0");
    } else if (strcmp(k, "+/-") == 0) {
        show(-value());
    } else if (k[0] == '%') {
        show(value() / 100);
    } else if (k[0] == '=') {
        apply();
        op = 0;
        fresh = 1;
    } else {
        if (!fresh || !op)
            apply();
        op = k[0];
        fresh = 1;
    }
}

static void draw(struct canvas *c) {
    gui_fill(c, 0, 0, c->w, c->h, RGB(235, 238, 244));
    gui_fill(c, 8, 8, W - 16, 40, RGB(225, 238, 225));
    gui_frame(c, 8, 8, W - 16, 40, RGB(150, 170, 150));
    gui_text(c, W - 20 - 8 * (int)strlen(display), 20, display, RGB(20, 30, 20));
    if (op) {
        char o[2] = { op, 0 };
        gui_text(c, 14, 20, o, RGB(90, 110, 90));
    }
    for (int r = 0; r < 5; r++)
        for (int k = 0; k < 4; k++) {
            uint32_t bg = k == 3 ? RGB(250, 215, 170) : r == 0 ? RGB(215, 222, 235) : RGB(250, 250, 252);
            gui_button(c, 8 + k * 56, 58 + r * 40, 52, 36, keys[r][k], bg);
        }
}

int main(void) {
    struct canvas c;
    int win = gui_window("Calculator", W, H, &c);
    if (win < 0) {
        printf("calculator: %s (start it from the desktop)\n", strerror(errno));
        return 1;
    }
    for (;;) {
        draw(&c);
        gui_present(win, &c);
        struct gui_event ev;
        if (gui_event(win, &ev, 60000) <= 0)
            continue;
        do {
        if (ev.type == GUI_CLOSE)
            return 0;
        if (ev.type == GUI_MOUSE) {
            for (int r = 0; r < 5; r++)
                for (int k = 0; k < 4; k++)
                    if (gui_inside(ev.x, ev.y, 8 + k * 56, 58 + r * 40, 52, 36))
                        press(keys[r][k]);
        } else if (ev.type == GUI_KEY) {
            char key[2] = { (char)ev.key, 0 };
            if (ev.key == '\n')
                press("=");
            else if (ev.key == '\b')
                press("<");
            else if (ev.key == 27)
                press("C");
            else if ((ev.key >= '0' && ev.key <= '9') || strchr("+-*/.%", ev.key))
                press(key);
        }
        } while (gui_event(win, &ev, 0) > 0);
    }
}
