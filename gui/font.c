#include <gui/font.h>

const uint8_t *font_glyph(char c) {
    if (c < 32 || c > 126)
        c = '?';
    return font8x16[c - 32];
}
