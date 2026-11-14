import struct
import sys
import zlib

W, H = 640, 400


def mix(a, b, t):
    t = max(0, min(255, t))
    return tuple((x * (255 - t) + y * t) // 255 for x, y in zip(a, b))


def hexrgb(v):
    return ((v >> 16) & 255, (v >> 8) & 255, v & 255)


def hash32(i, layer):
    x = (i * 374761393 + layer * 668265263) & 0xFFFFFFFF
    x = ((x ^ (x >> 13)) * 1274126177) & 0xFFFFFFFF
    return x ^ (x >> 16)


def noise(x, step, amp, layer):
    i, f = divmod(x, step)
    a = hash32(i, layer) % (amp + 1)
    b = hash32(i + 1, layer) % (amp + 1)
    t = f * 256 // step
    t = t * t * (768 - 2 * t) // 65536
    return a + (b - a) * t // 256


def sharp(v, amp):
    return amp - 2 * abs(v - amp // 2)


def ridge(x, layer, height):
    big, mid = height * 6 // 10, height * 3 // 10
    x += 4000
    return (noise(x, 150, big, layer) * 2 // 3 + sharp(noise(x, 55, big, layer + 3), big) // 2
            + sharp(noise(x, 18, mid, layer + 7), mid) // 3)


def render():
    top, middle, glow = hexrgb(0x060A1E), hexrgb(0x1C2466), hexrgb(0x8A5CB8)
    far, mid, near, water = hexrgb(0x3A4C8E), hexrgb(0x22306A), hexrgb(0x0C1230), hexrgb(0x0A1238)
    horizon = H * 64 // 100
    px = [[(0, 0, 0)] * W for _ in range(H)]
    split = horizon * 55 // 100
    for y in range(horizon):
        c = mix(top, middle, y * 255 // split) if y < split else mix(middle, glow, (y - split) * 255 // (horizon - split))
        px[y] = [c] * W
    seed = 0x9E3779B9
    for _ in range(W * horizon // 900):
        seed = (seed * 1103515245 + 12345) & 0x7FFFFFFF
        x = seed % W
        seed = (seed * 1103515245 + 12345) & 0x7FFFFFFF
        y = seed % (horizon * 3 // 4)
        px[y][x] = mix(px[y][x], (230, 235, 255), 140 + seed % 115)
    mx, my, r = W * 74 // 100, horizon * 30 // 100, horizon // 3
    for y in range(max(0, my - r), min(horizon, my + r)):
        for x in range(max(0, mx - r), min(W, mx + r)):
            d2 = (x - mx) ** 2 + (y - my) ** 2
            if d2 < r * r:
                px[y][x] = mix(px[y][x], (190, 200, 255), 70 - d2 * 70 // (r * r))
            if d2 <= 64:
                px[y][x] = (236, 238, 255)
    layers = [(horizon - H // 14, H * 36 // 100, 1, mix(far, (200, 210, 255), 50), mix(mid, near, 80), True),
              (horizon - H // 40, H * 16 // 100, 2, mid, near, False),
              (horizon + 2, H * 5 // 100, 3, near, near, False)]
    for base, height, layer, c_top, c_bottom, snow in layers:
        for x in range(W):
            peak = max(0, base - ridge(x, layer, height))
            line = base - height * 55 // 100 - peak
            for y in range(peak, horizon):
                c = mix(c_top, c_bottom, (y - peak) * 255 // (horizon - peak + 1))
                if snow and line > 0 and y - peak < line // 2:
                    c = mix(c, (225, 232, 255), 200 - (y - peak) * 160 // (line // 2 + 4))
                px[y][x] = c
    for y in range(horizon, H):
        src = max(0, 2 * horizon - y - 1)
        depth = (y - horizon) * 255 // (H - horizon)
        shift = hash32(y, 99) % 3 - 1
        row = px[src]
        px[y] = [mix(row[min(W - 1, max(0, x + shift))], water, 110 + depth // 3) for x in range(W)]
    return px


def write_png(path, px):
    raw = b"".join(b"\0" + bytes(v for p in row for v in p) for row in px)

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(raw, 9)))
        f.write(chunk(b"IEND", b""))


if __name__ == "__main__":
    write_png(sys.argv[1], render())
