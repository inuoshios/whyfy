#!/usr/bin/env python3
"""Generate native/windows/whyfy.ico (PNG-compressed ICO entries).

The icon is the Whyfy orb: a teal rounded square with an off-white infinity loop.
Only the Python standard library is used so the icon can be rebuilt anywhere.
"""
import math
import os
import struct
import zlib

SIZES = [16, 20, 24, 32, 40, 48, 64, 128, 256]

# Orb gradient endpoints (same palette as the popover orb) and infinity ink.
A = (63, 152, 141)
B = (12, 43, 40)
INK = (244, 255, 252)


def clamp(v, lo=0.0, hi=1.0):
    return lo if v < lo else hi if v > hi else v


def mix(c1, c2, t):
    return tuple(c1[i] + (c2[i] - c1[i]) * t for i in range(3))


def sample_infinity(n=240):
    """Polyline points of a lemniscate of Bernoulli in [-1, 1] x [-1, 1]."""
    pts = []
    for i in range(n + 1):
        t = 2.0 * math.pi * i / n
        denom = 1.0 + math.sin(t) ** 2
        x = math.cos(t) / denom
        y = math.sin(t) * math.cos(t) / denom
        # Normalise to fill the icon nicely (raw y range is about ±0.35).
        pts.append((x * 0.98, y * 1.48))
    return pts


INF = sample_infinity()


def seg_dist2(px, py, ax, ay, bx, by):
    vx, vy = bx - ax, by - ay
    wx, wy = px - ax, py - ay
    denom = vx * vx + vy * vy
    t = 0.0 if denom == 0 else clamp((wx * vx + wy * vy) / denom)
    dx, dy = px - (ax + t * vx), py - (ay + t * vy)
    return dx * dx + dy * dy


def inf_dist(px, py):
    d2 = 1e9
    for i in range(len(INF) - 1):
        ax, ay = INF[i]
        bx, by = INF[i + 1]
        # Quick reject.
        if min(ax, bx) - 0.45 > px or max(ax, bx) + 0.45 < px or min(ay, by) - 0.45 > py or max(ay, by) + 0.45 < py:
            continue
        v = seg_dist2(px, py, ax, ay, bx, by)
        if v < d2:
            d2 = v
    return math.sqrt(d2)


def rounded_rect_dist(x, y, half, rad):
    qx = abs(x) - (half - rad)
    qy = abs(y) - (half - rad)
    ax, ay = max(qx, 0.0), max(qy, 0.0)
    return math.sqrt(ax * ax + ay * ay) + min(max(qx, qy), 0.0) - rad


def render(size):
    ss = 4 if size <= 64 else 2
    out = bytearray()
    for py in range(size):
        for px in range(size):
            acc = [0.0, 0.0, 0.0, 0.0]
            for sy in range(ss):
                for sx in range(ss):
                    # Unit coordinates in [-1, 1], y down.
                    x = ((px + (sx + 0.5) / ss) / size) * 2.0 - 1.0
                    y = ((py + (sy + 0.5) / ss) / size) * 2.0 - 1.0
                    # Rounded square with a small margin.
                    margin = 0.06
                    half = 1.0 - margin
                    sd = rounded_rect_dist(x, y, half, 0.44)
                    if sd > 0.0:
                        continue
                    # Diagonal gradient.
                    t = clamp((x + y + 2.0) / 4.0)
                    col = mix(A, B, t)
                    # Infinity loop stroke.
                    di = inf_dist(x / 1.0, y / 1.0)
                    ink_w = 0.165
                    if di < ink_w:
                        blend = clamp((ink_w - di) / 0.03)
                        col = mix(col, INK, blend)
                    acc[0] += col[0]
                    acc[1] += col[1]
                    acc[2] += col[2]
                    acc[3] += 255.0
            n = float(ss * ss)
            r = int(round(acc[0] / n))
            g = int(round(acc[1] / n))
            b = int(round(acc[2] / n))
            a = int(round(acc[3] / n))
            # RGB is averaged independently; premultiply-correct unassociated RGB.
            if a > 0:
                cover = a / 255.0
                r = int(round(acc[0] / (n * cover)))
                g = int(round(acc[1] / (n * cover)))
                b = int(round(acc[2] / (n * cover)))
            out.extend((min(255, r), min(255, g), min(255, b), a))
    return bytes(out)


def png_bytes(width, height, rgba):
    raw = bytearray()
    stride = width * 4
    for y in range(height):
        raw.append(0)
        raw.extend(rgba[y * stride : (y + 1) * stride])

    def chunk(kind, data):
        c = kind + data
        return struct.pack(">I", len(data)) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF)

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b"")


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    dest = os.path.join(here, "whyfy.ico")
    images = []
    for s in SIZES:
        rgba = render(s)
        images.append((s, png_bytes(s, s, rgba)))
    header = struct.pack("<HHH", 0, 1, len(images))
    offset = 6 + 16 * len(images)
    entries = bytearray()
    blob = bytearray()
    for s, data in images:
        w = 0 if s >= 256 else s
        entries.extend(struct.pack("<BBBBHHII", w, w, 0, 0, 1, 32, len(data), offset))
        blob.extend(data)
        offset += len(data)
    with open(dest, "wb") as f:
        f.write(header)
        f.write(entries)
        f.write(blob)
    print(f"wrote {dest} ({len(header) + len(entries) + len(blob)} bytes)")


if __name__ == "__main__":
    main()
