import os
import sys

def main(folder, dst):
    palette = {}
    for line in open(os.path.join(folder, "palette.txt")):
        parts = line.split()
        if len(parts) == 2 and not line.startswith("#"):
            palette[parts[0]] = int(parts[1], 16)
    names = sorted(f[:-4] for f in os.listdir(folder) if f.endswith(".txt") and f != "palette.txt")
    with open(dst, "w") as out:
        out.write("#include <gui/icons.h>\n\n")
        for name in names:
            rows = [l.rstrip("\n") for l in open(os.path.join(folder, name + ".txt")) if l.strip()]
            px = []
            for row in rows[:16]:
                row = (row + "." * 16)[:16]
                px.append([0xFF000000 if c == "." else palette[c] for c in row])
            out.write("static const uint32_t icon_%s[ICON_SIZE * ICON_SIZE] = {\n" % name)
            for y in range(32):
                out.write("    " + ", ".join("0x%08x" % px[y // 2][x // 2] for x in range(32)) + ",\n")
            out.write("};\n\n")
        out.write("const struct icon icons[] = {\n")
        for name in names:
            out.write('    { "%s", icon_%s },\n' % (name, name))
        out.write("    { 0, 0 },\n};\n")

main(sys.argv[1], sys.argv[2])
