import math
import struct
import sys

RATE = 22050
notes = [(880.0, 0.18), (1318.5, 0.32)]
samples = []
for freq, length in notes:
    count = int(RATE * length)
    for i in range(count):
        fade = min(1.0, i / 200.0, (count - i) / 1500.0)
        samples.append(int(12000 * fade * math.sin(2 * math.pi * freq * i / RATE)))
data = struct.pack("<%dh" % len(samples), *samples)
header = b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVE"
header += b"fmt " + struct.pack("<IHHIIHH", 16, 1, 1, RATE, RATE * 2, 2, 16)
header += b"data" + struct.pack("<I", len(data))
with open(sys.argv[1], "wb") as f:
    f.write(header + data)
