#include <libc.h>

extern const uint8_t font8x16[95][16];

int main(int argc, char **argv) {
    if (argc < 2) {
        puts("usage: banner <text>");
        return 1;
    }
    char text[16] = "";
    for (int i = 1; i < argc && strlen(text) < 12; i++) {
        if (i > 1)
            strcat(text, " ");
        strncpy(text + strlen(text), argv[i], 12 - strlen(text));
    }
    for (int row = 2; row < 14; row++) {
        char line[128];
        int n = 0;
        for (const char *c = text; *c && n < 120; c++) {
            const uint8_t *g = font8x16[(*c >= 32 && *c < 127 ? *c : '?') - 32];
            for (int bit = 0; bit < 8; bit++)
                line[n++] = g[row] & (0x80 >> bit) ? '#' : ' ';
            line[n++] = ' ';
        }
        while (n > 0 && line[n - 1] == ' ')
            n--;
        line[n] = 0;
        puts(line);
    }
    return 0;
}
