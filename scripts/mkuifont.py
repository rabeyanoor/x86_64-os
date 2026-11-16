import os
import sys
from PIL import Image, ImageDraw, ImageFont


def render(ttf, size, name, out):
    font = ImageFont.truetype(ttf, size)
    ascent, descent = font.getmetrics()
    lines = ["font %s %d %d" % (name, ascent, ascent + descent)]
    for code in range(32, 127):
        ch = chr(code)
        advance = round(font.getlength(ch))
        box = font.getbbox(ch)
        w, h = max(0, box[2] - box[0]), max(0, box[3] - box[1])
        lines.append("glyph %d %d %d %d %d %d" % (code, advance, box[0], box[1], w, h))
        if not w or not h:
            continue
        img = Image.new("L", (w, h), 0)
        ImageDraw.Draw(img).text((-box[0], -box[1]), ch, font=font, fill=255)
        px = img.load()
        for y in range(h):
            lines.append("".join("%02x" % px[x, y] for x in range(w)))
    with open(out, "w") as f:
        f.write("\n".join(lines) + "\n")


def main(folder, out_dir):
    for ttf, size, name in [("Inter-Regular.ttf", 13, "regular"), ("Inter-SemiBold.ttf", 13, "bold"),
                            ("Inter-Bold.ttf", 26, "large")]:
        render(os.path.join(folder, ttf), size, name, os.path.join(out_dir, "inter-%s.txt" % name))


main(sys.argv[1], sys.argv[2])
