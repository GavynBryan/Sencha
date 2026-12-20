#!/usr/bin/env python3
"""Draws the textures a splash is made of: engine/assets/textures/engine/splash_*.png.

Each is a sheet of 2 x 2 variations for a particle's flipbook, straight alpha, the same every run.
The top of a cell leads the way the particle moves.

    python3 scripts/gen_splash_textures.py [output directory]
"""

import sys
from pathlib import Path

import numpy as np
from PIL import Image

VARIATIONS = 4
# Drawn this much larger and averaged down, for clean edges.
OVERSAMPLE = 2


def smoothstep(low, high, value):
    t = np.clip((value - low) / (high - low), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def cell_axes(size):
    """Across from -1 to 1, and up from -1 at the bottom to 1 at the top."""
    steps = (np.arange(size) + 0.5) / size * 2.0 - 1.0
    return np.meshgrid(steps, -steps)


def value_noise(rng, x, y, frequency):
    """Smooth noise from 0 to 1, `frequency` bumps across a cell."""
    lattice = rng.random((64, 64))
    u, v = x * 0.5 * frequency, y * 0.5 * frequency
    i, j = np.floor(u).astype(int), np.floor(v).astype(int)
    fu, fv = smoothstep(0.0, 1.0, u - i), smoothstep(0.0, 1.0, v - j)

    def corner(across, up):
        return lattice[(j + up) % 64, (i + across) % 64]

    low = corner(0, 0) * (1 - fu) + corner(1, 0) * fu
    high = corner(0, 1) * (1 - fu) + corner(1, 1) * fu
    return low * (1 - fv) + high * fv


def layered_noise(rng, x, y, frequency, layers):
    total, weight = 0.0, 0.0
    for layer in range(layers):
        share = 0.5**layer
        total = total + value_noise(rng, x, y, frequency * 2**layer) * share
        weight += share
    return total / weight


def holes(rng, x, y, count):
    """How far each point is from the nearest of `count` scattered ones."""
    points = rng.uniform(-1.0, 1.0, (count, 2))
    distance = np.full_like(x, 4.0)
    for px, py in points:
        distance = np.minimum(distance, np.hypot(x - px, y - py))
    return distance


def drop(x, y, at, head, tail):
    """One drop: round at its top, drawn out `tail` long below."""
    along = np.clip((at[1] - y) / max(tail, 1e-3), 0.0, 1.0)
    radius = head * (1.0 - along) ** 0.7
    away = np.hypot(x - at[0], np.where(y > at[1], y - at[1], np.maximum(at[1] - tail - y, 0.0)))
    return smoothstep(0.02, -0.02, away - radius), along


def droplet(rng, x, y, variation):
    shapes = [
        [((0.0, 0.5), 0.26, 1.2)],
        [((0.04, 0.68), 0.15, 0.9), ((-0.03, -0.42), 0.09, 0.2), ((0.05, -0.74), 0.06, 0.08)],
        [((-0.2, 0.5), 0.17, 0.55), ((0.24, -0.12), 0.13, 0.6)],
        [((0.0, 0.12), 0.32, 0.6), ((0.14, -0.72), 0.07, 0.06)],
    ]
    alpha, shade = np.zeros_like(x), np.full_like(x, 0.8)
    for at, head, tail in shapes[variation]:
        inside, along = drop(x, y, at, head, tail)
        alpha = np.maximum(alpha, inside * (1.0 - 0.55 * along))
        glint = np.exp(-(((x - at[0] + head * 0.3) ** 2 + (y - at[1] - head * 0.2) ** 2) / (head * 0.45) ** 2))
        shade = np.where(inside > 0.01, 0.72 + 0.28 * glint, shade)
    return shade, alpha


def sheet(rng, x, y, variation):
    """A film of water flaring from a narrow foot, its upper edge torn into fingers."""
    up = (y + 0.94) / 1.8
    spread = 0.16 + 0.66 * np.clip(up, 0.0, 1.0) ** 0.8
    bend = 0.14 * np.sin(up * 2.4 + variation * 1.7)
    across = (x - bend) / spread
    fingers = value_noise(rng, across * 0.9, np.zeros_like(x), 9) * 0.65 + value_noise(rng, across, y * 0.2, 17) * 0.35
    edge = 0.44 + 0.6 * fingers * (1.0 - 0.35 * across**2)
    body = smoothstep(0.0, 0.14, edge - up) * smoothstep(0.0, 0.08, up) * smoothstep(1.0, 0.78, np.abs(across))
    strands = layered_noise(rng, across * 0.95, y * 0.22, 14, 3)
    torn = smoothstep(0.05, 0.13, holes(rng, across, y * 1.1, 16) + (1.0 - np.clip(up, 0.0, 1.0)) * 0.22)
    rim = smoothstep(0.2, 0.0, edge - up)
    alpha = body * np.clip(0.2 + 0.75 * smoothstep(0.34, 0.68, strands) + 0.5 * rim, 0.0, 1.0) * (0.18 + 0.82 * torn)
    beads = np.zeros_like(x)
    for _ in range(26):
        at = rng.uniform(-0.75, 0.75), rng.uniform(0.15, 0.88)
        radius = rng.uniform(0.012, 0.034)
        beads = np.maximum(beads, smoothstep(0.012, -0.012, np.hypot(x - at[0], y - at[1]) - radius))
    shade = np.clip(0.62 + 0.5 * (strands - 0.35) + 0.3 * rim, 0.0, 1.0)
    return np.maximum(shade, beads * 0.95), np.maximum(alpha, beads * 0.9)


def spray(rng, x, y, variation):
    """A ragged puff with drops in it."""
    lobes = np.zeros_like(x)
    for _ in range(7):
        at = rng.uniform(-0.38, 0.38, 2)
        reach = rng.uniform(0.2, 0.42)
        lobes = lobes + np.exp(-((x - at[0]) ** 2 + (y - at[1]) ** 2) / reach**2) * 0.5
    puff = np.clip(lobes, 0.0, 1.0) * smoothstep(0.3, 0.75, layered_noise(rng, x, y, 5, 4))
    grit = np.zeros_like(x)
    for _ in range(150):
        radius = rng.uniform(0.006, 0.02)
        at = np.clip(rng.normal(0.0, 0.36, 2), -0.85, 0.85)
        grit = np.maximum(grit, smoothstep(0.01, -0.008, np.hypot(x - at[0], y - at[1]) - radius) * rng.uniform(0.4, 1.0))
    within = smoothstep(0.96, 0.6, np.hypot(x, y))
    return np.clip(0.8 + 0.2 * grit, 0.0, 1.0), np.clip(puff * 0.6 + grit * 0.75, 0.0, 1.0) * within


def foam_walls(rng, x, y, count):
    """1 on the walls between `count` bubbles, falling to 0 inside each."""
    nearest, second = np.full_like(x, 4.0), np.full_like(x, 4.0)
    for px, py in rng.uniform(-1.0, 1.0, (count, 2)):
        distance = np.hypot(x - px, y - py)
        second = np.minimum(second, np.maximum(distance, nearest))
        nearest = np.minimum(nearest, distance)
    return smoothstep(0.05, 0.008, second - nearest)


def ring(rng, x, y, variation):
    """A broken ring of foam, as seen from over it."""
    angle = np.arctan2(y, x)
    wander = layered_noise(rng, np.cos(angle) * 0.9, np.sin(angle) * 0.9, 4, 3) - 0.5
    radius = np.hypot(x, y) + 0.24 * wander
    band = np.exp(-(((radius - 0.7) / 0.1) ** 2)) + 0.4 * np.exp(-(((radius - 0.5) / 0.17) ** 2))
    thick = smoothstep(0.42, 0.7, layered_noise(rng, x, y, 9, 4))
    walls = np.maximum(foam_walls(rng, x, y, 190), 0.7 * foam_walls(rng, x, y, 620))
    alpha = band * np.clip(0.75 * walls + 0.9 * thick, 0.0, 1.0)
    within = smoothstep(0.97, 0.88, np.hypot(x, y))
    return np.clip(0.78 + 0.22 * np.maximum(walls, thick), 0.0, 1.0), np.clip(alpha, 0.0, 1.0) * within


def draw_sheet(draw, cell, seed):
    large = cell * OVERSAMPLE
    x, y = cell_axes(large)
    sheet_pixels = np.zeros((cell * 2, cell * 2, 4), dtype=np.uint8)
    for variation in range(VARIATIONS):
        shade, alpha = draw(np.random.default_rng([seed, variation]), x, y, variation)
        pixels = np.stack([shade, shade, shade, alpha], axis=-1)
        pixels = pixels.reshape(cell, OVERSAMPLE, cell, OVERSAMPLE, 4).mean(axis=(1, 3))
        row, column = divmod(variation, 2)
        target = np.round(np.clip(pixels, 0.0, 1.0) * 255.0).astype(np.uint8)
        sheet_pixels[row * cell : (row + 1) * cell, column * cell : (column + 1) * cell] = target
    return Image.fromarray(sheet_pixels)


def main():
    default = Path(__file__).resolve().parent.parent / "engine/assets/textures/engine"
    output = Path(sys.argv[1]) if len(sys.argv) > 1 else default
    for name, draw, cell, seed in (
        ("droplet", droplet, 64, 1),
        ("sheet", sheet, 256, 2),
        ("spray", spray, 128, 3),
        ("ring", ring, 256, 4),
    ):
        draw_sheet(draw, cell, seed).save(output / f"splash_{name}.png", optimize=True)


if __name__ == "__main__":
    main()
