#include <libc.h>

static const char *p;
static int error;

static double parse_sum(void);

static void skip(void) {
    while (*p == ' ')
        p++;
}

static double parse_atom(void) {
    skip();
    if (*p == '(') {
        p++;
        double v = parse_sum();
        skip();
        if (*p == ')')
            p++;
        else
            error = 1;
        return v;
    }
    if (*p == '-') {
        p++;
        return -parse_atom();
    }
    double v = 0, scale = 0;
    int digits = 0;
    while ((*p >= '0' && *p <= '9') || *p == '.') {
        if (*p == '.') {
            scale = 1;
        } else {
            v = v * 10 + (*p - '0');
            if (scale)
                scale *= 10;
            digits++;
        }
        p++;
    }
    if (!digits)
        error = 1;
    return scale ? v / scale : v;
}

static double parse_power(void) {
    double base = parse_atom();
    skip();
    if (*p == '^') {
        p++;
        double e = parse_power();
        double r = 1;
        int n = (int)e;
        for (int i = 0; i < (n < 0 ? -n : n); i++)
            r *= base;
        return n < 0 ? 1 / r : r;
    }
    return base;
}

static double parse_product(void) {
    double v = parse_power();
    for (;;) {
        skip();
        char op = *p;
        if (op != '*' && op != '/' && op != '%')
            return v;
        p++;
        double r = parse_power();
        if (op == '*')
            v *= r;
        else if (r == 0)
            error = 2;
        else if (op == '/')
            v /= r;
        else
            v = (double)((int64_t)v % (int64_t)r);
    }
}

static double parse_sum(void) {
    double v = parse_product();
    for (;;) {
        skip();
        if (*p == '+') {
            p++;
            v += parse_product();
        } else if (*p == '-') {
            p++;
            v -= parse_product();
        } else {
            return v;
        }
    }
}

int main(int argc, char **argv) {
    if (argc < 2) {
        puts("usage: expr \"2 * (3 + 4) ^ 2\"");
        return 1;
    }
    char text[256] = "";
    for (int i = 1; i < argc; i++) {
        strcat(text, argv[i]);
        strcat(text, " ");
    }
    p = text;
    double v = parse_sum();
    skip();
    if (*p)
        error = 1;
    if (error) {
        puts(error == 2 ? "expr: division by zero" : "expr: syntax error");
        return 1;
    }
    char out[48];
    snprintf(out, sizeof out, "%.6f", v);
    char *end = out + strlen(out) - 1;
    while (end > out && *end == '0')
        *end-- = 0;
    if (*end == '.')
        *end = 0;
    puts(out);
    return 0;
}
