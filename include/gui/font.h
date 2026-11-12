#pragma once

#include <stdint.h>

extern const uint8_t font8x16[95][16];

const uint8_t *font_glyph(char c);
