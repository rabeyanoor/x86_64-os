import sys


def load(path):
    glyphs, name, ascent, height = {}, None, 0, 0
    current = None
    for line in open(path):
        parts = line.split()
        if not parts:
            continue
        if parts[0] == "font":
            name, ascent, height = parts[1], int(parts[2]), int(parts[3])
        elif parts[0] == "glyph":
            code, adv, xo, yo, w, h = map(int, parts[1:])
            current = glyphs[code] = {"adv": adv, "xo": xo, "yo": yo, "w": w, "h": h, "px": []}
        else:
            current["px"].extend(int(parts[0][i:i + 2], 16) for i in range(0, len(parts[0]), 2))
    return name, ascent, height, glyphs


def main(out, paths):
    with open(out, "w") as f:
        f.write("#include <gui/uifont.h>\n\n")
        for path in paths:
            name, ascent, height, glyphs = load(path)
            data, offsets = [], {}
            for code in range(32, 127):
                offsets[code] = len(data)
                data.extend(glyphs[code]["px"])
            f.write("static const uint8_t %s_px[] = {\n" % name)
            for i in range(0, len(data), 24):
                f.write("    " + ", ".join(str(v) for v in data[i:i + 24]) + ",\n")
            f.write("    0,\n};\n\n")
            f.write("static const struct ui_glyph %s_glyphs[95] = {\n" % name)
            for code in range(32, 127):
                g = glyphs[code]
                f.write("    { %d, %d, %d, %d, %d, %d },\n" % (g["adv"], g["xo"], g["yo"], g["w"], g["h"], offsets[code]))
            f.write("};\n\n")
            f.write("const struct ui_font uifont_%s = { %d, %d, %s_glyphs, %s_px };\n\n" % (name, ascent, height, name, name))


main(sys.argv[1], sys.argv[2:])
