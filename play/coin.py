"""Draws the icon of the program, build/coin.ico: a gold coin with a bullet hole. No other packages.   python play/coin.py"""
import math
import pathlib
import struct
import zlib

OUT = pathlib.Path(__file__).resolve().parent.parent / "build/coin.ico"


def colour(x, y):
    """picture from -1 to 1 -> red, green, blue, alpha"""
    r = math.hypot(x, y)
    if r > 0.96:
        return 0, 0, 0, 0
    light = 0.5 - 0.35 * (x + y)  # from the upper left
    if r > 0.88:
        return 92, 52, 0, 255
    if r > 0.70:
        return tuple(max(0, min(255, int(v * (0.72 + 0.4 * light)))) for v in (255, 190, 20)) + (255,)
    if r > 0.66:
        return 150, 92, 0, 255
    hx, hy = x - 0.05, y + 0.02
    h, a = math.hypot(hx, hy), math.atan2(hy, hx)
    if h < 0.20:
        return 20, 14, 12, 255
    if h < 0.27:
        return 122, 74, 0, 255
    for k, long in enumerate((0.58, 0.44, 0.62, 0.40, 0.55, 0.48)):  # cracks
        d = (a - k * math.pi / 3 - 0.3 - 0.25 * math.sin(9 * h + k) + math.pi) % (2 * math.pi) - math.pi
        if h < long and abs(d) * h < 0.035 * (1 - h / long) + 0.008:
            return 96, 56, 0, 255
    return tuple(max(0, min(255, int(v * (0.80 + 0.45 * light)))) for v in (255, 208, 48)) + (255,)


def picture(n):
    rows, s = bytearray(), 4
    for j in range(n):
        rows.append(0)
        for i in range(n):
            p = [colour(((i + (a + 0.5) / s) / n) * 2 - 1, ((j + (b + 0.5) / s) / n) * 2 - 1) for a in range(s) for b in range(s)]
            alpha = sum(c[3] for c in p)
            rows += bytes([sum(c[k] * c[3] for c in p) // alpha if alpha else 0 for k in range(3)] + [alpha // len(p)])

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">2I5B", n, n, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(bytes(rows), 9)) + chunk(b"IEND", b"")


if __name__ == "__main__":
    sizes = (16, 24, 32, 48, 64, 128, 256)
    pictures, at = [picture(n) for n in sizes], 6 + 16 * len(sizes)
    head = struct.pack("<3H", 0, 1, len(sizes))
    for n, p in zip(sizes, pictures):
        head += struct.pack("<4B2H2I", n % 256, n % 256, 0, 0, 1, 32, len(p), at)
        at += len(p)
    OUT.write_bytes(head + b"".join(pictures))
    print(OUT, at, "bytes")
