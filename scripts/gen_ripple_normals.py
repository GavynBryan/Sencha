#!/usr/bin/env python3
"""Writes the engine's tiling ripple normal map: random waves, each a whole number of times across."""

import math
import random
import struct
import sys
import zlib

SIZE = 512
WAVES = 72
# How far the steepest slope leans the stored normal.
STEEPEST = 0.75


def slopes():
    """The height field's slope in x and y, from waves that wrap at the tile's edge."""
    rng = random.Random(1746)
    waves = []
    for _ in range(WAVES):
        cycles = 2.0 * 11.0 ** rng.random()
        angle = rng.uniform(0.0, 2.0 * math.pi)
        fx, fy = round(cycles * math.cos(angle)), round(cycles * math.sin(angle))
        if fx == 0 and fy == 0:
            continue
        length = math.hypot(fx, fy)
        # Long waves stand taller, so their slopes are about as steep as short ones'.
        waves.append((fx, fy, rng.uniform(0.0, 2.0 * math.pi), 1.0 / length**1.1))
    turn = 2.0 * math.pi / SIZE
    sine = [math.sin(turn * i) for i in range(SIZE)]
    cosine = [math.cos(turn * i) for i in range(SIZE)]
    sx = [[0.0] * SIZE for _ in range(SIZE)]
    sy = [[0.0] * SIZE for _ in range(SIZE)]
    for fx, fy, start, height in waves:
        cs, ss = math.cos(start), math.sin(start)
        for y in range(SIZE):
            rx, ry = sx[y], sy[y]
            row = fy * y
            for x in range(SIZE):
                at = (fx * x + row) % SIZE
                slope = height * (cosine[at] * cs - sine[at] * ss)
                rx[x] += slope * fx
                ry[x] += slope * fy
    return sx, sy


def png(rows):
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    header = struct.pack(">IIBBBBB", SIZE, SIZE, 8, 2, 0, 0, 0)
    data = zlib.compress(b"".join(b"\0" + row for row in rows), 9)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", data) + chunk(b"IEND", b"")


def main(path):
    sx, sy = slopes()
    steepest = max(math.hypot(a, b) for ra, rb in zip(sx, sy) for a, b in zip(ra, rb))
    rows = []
    for ra, rb in zip(sx, sy):
        row = bytearray()
        for a, b in zip(ra, rb):
            nx, ny = -a / steepest * STEEPEST, -b / steepest * STEEPEST
            nz = math.sqrt(max(1.0 - nx * nx - ny * ny, 0.0))
            row += bytes(round((n * 0.5 + 0.5) * 255) for n in (nx, ny, nz))
        rows.append(bytes(row))
    with open(path, "wb") as out:
        out.write(png(rows))


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "engine/assets/textures/engine/ripples.png")
