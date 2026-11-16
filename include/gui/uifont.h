#pragma once

#include <stdint.h>

struct ui_glyph {
    int16_t advance, x, y;
    uint16_t w, h;
    uint32_t offset;
};

struct ui_font {
    int ascent, height;
    const struct ui_glyph *glyphs;
    const uint8_t *px;
};

extern const struct ui_font uifont_regular, uifont_bold, uifont_large;
