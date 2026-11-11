import sys

def main(src, dst):
    glyphs = {}
    current = None
    for line in open(src):
        line = line.rstrip("\n")
        if not line or line.startswith("#") and current is None:
            continue
        if line.startswith("char "):
            current = int(line.split()[1])
            glyphs[current] = []
        elif current is not None and len(glyphs[current]) < 16:
            glyphs[current].append(sum(0x80 >> i for i, c in enumerate(line[:8]) if c == "#"))
    with open(dst, "w") as out:
        out.write("#include <stdint.h>\n\nconst uint8_t font8x16[95][16] = {\n")
        for c in range(32, 127):
            rows = glyphs.get(c, [0] * 16) + [0] * 16
            out.write("    {" + ", ".join("0x%02x" % v for v in rows[:16]) + "},\n")
        out.write("};\n")

main(sys.argv[1], sys.argv[2])
