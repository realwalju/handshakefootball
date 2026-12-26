"""Writes the tileable source textures for the pitch into Tools/textures. Needs numpy and Pillow, takes a minute.

  python Tools/make_pitch_textures.py      then      python Tools/td.py script Tools/make_turf.py --rendering

T_TurfBlades  one metre of mown grass seen from above, rendered from modelled blades that lean towards +V.
              R shade (mean 0.5), G height, B and A the surface normal's X and Y.
T_TurfNoise   everything larger than a blade. R patches, G tufts, B mower streaks along V, A scuffs.
"""
import os
import numpy as np
from PIL import Image

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "textures")
N = 1024
rng = np.random.default_rng(11)


def noise(low, high, stretch=1.0, slope=0.0):
    """Tileable noise with `low` to `high` waves per tile, evenly spread over 0..1. `stretch` draws it out along V."""
    f = np.fft.fftfreq(N) * N
    r = np.hypot(f[None, :], f[:, None] * stretch)
    band = ((r >= low) & (r <= high)) * np.maximum(r, 1.0) ** -slope
    a = np.real(np.fft.ifft2(np.fft.fft2(rng.standard_normal((N, N))) * band))
    return np.argsort(np.argsort(a, axis=None)).reshape(N, N) / (N * N - 1.0)


def blur(a, radius):
    """Wrapping Gaussian blur, radius in pixels."""
    f = np.fft.fftfreq(len(a))
    g = np.exp(-2.0 * (np.pi * radius) ** 2 * (f[None, :] ** 2 + f[:, None] ** 2))
    return np.real(np.fft.ifft2(np.fft.fft2(a) * g))


def blades(count=30000, batch=1500):
    """Draws every blade as a bent, folded strip, highest on top, at twice the size it is saved at."""
    n = N * 2
    cm = n / 100.0
    root = rng.uniform(0, n, (count, 2))
    turn = rng.normal(0.0, 0.62, count)
    lean = np.clip(rng.normal(0.95, 0.24, count), 0.2, 1.35)
    length = np.clip(rng.normal(2.9, 0.4, count), 1.6, 3.8) * cm
    width = rng.uniform(0.24, 0.42, count) * cm
    tint = np.clip(rng.normal(1.0, 0.2, count), 0.45, 1.6)
    along = np.stack([np.sin(turn), np.cos(turn)], 1)
    across = np.stack([along[:, 1], -along[:, 0]], 1)

    height, colour = np.zeros((n, n)), np.full((n, n), 0.35)
    normal = np.zeros((n, n, 2))
    t = np.linspace(0.0, 1.0, 72)[:, None, None]
    w = np.linspace(-0.5, 0.5, 9)[None, :, None]
    for i in range(0, count, batch):
        b = slice(i, i + batch)
        bend = lean[b] * (0.55 + 0.45 * t)
        reach = length[b] * t * np.sin(bend)
        side = width[b] * (1.0 - 0.75 * t ** 2.5) * w
        fold = 0.45 * np.sign(w)  # the blade is folded along its midrib
        x = root[b, 0] + along[b, 0] * reach + across[b, 0] * side
        y = root[b, 1] + along[b, 1] * reach + across[b, 1] * side
        z = length[b] * t * np.cos(bend) / cm - 0.15 * abs(w)
        shade = tint[b] * (0.62 + 0.38 * t) * (1.0 - 0.22 * (abs(w) < 0.1))
        nx = -along[b, 0] * np.cos(bend) + across[b, 0] * fold
        ny = -along[b, 1] * np.cos(bend) + across[b, 1] * fold

        x, y, z, shade, nx, ny = (np.broadcast_to(a, z.shape).ravel() for a in (x, y, z, shade, nx, ny))
        cell = (np.floor(y).astype(int) % n) * n + np.floor(x).astype(int) % n
        order = np.lexsort((z, cell))
        top = order[np.append(np.diff(cell[order]) > 0, True)]  # the highest point of this batch in every pixel
        top = top[z[top] > height.ravel()[cell[top]]]
        at = cell[top]
        height.flat[at], colour.flat[at] = z[top], shade[top]
        normal.reshape(-1, 2)[at] = np.stack([nx[top], ny[top]], 1)

    # Gaps between the blades are in shade. Then take out anything broader than a tuft, so that a tile
    # repeated across the pitch never shows a pattern.
    shut = np.clip(1.0 - 0.55 * (blur(height, 10.0) - height), 0.3, 1.25)
    colour = colour * shut
    colour /= blur(colour, 90.0)
    height /= height.max()
    normal -= normal.mean((0, 1))
    full = np.dstack([colour * 0.5, height, normal * 0.5 + 0.5])
    return full.reshape(N, 2, N, 2, 4).mean((1, 3))


def scuffs(count=420):
    """Stud marks and divots: short soft strokes, clustered."""
    a = np.zeros((N, N))
    y, x = np.mgrid[0:N, 0:N]
    for _ in range(count):
        cx, cy, turn = rng.uniform(0, N), rng.uniform(0, N), rng.uniform(0, np.pi)
        long, wide = rng.uniform(4, 22), rng.uniform(2, 6)
        dx, dy = (x - cx + N / 2) % N - N / 2, (y - cy + N / 2) % N - N / 2
        u = (dx * np.cos(turn) + dy * np.sin(turn)) / long
        v = (-dx * np.sin(turn) + dy * np.cos(turn)) / wide
        a = np.maximum(a, rng.uniform(0.35, 1.0) * np.exp(-(u * u + v * v)))
    return a * (0.55 + 0.9 * noise(40, 260))


def save(name, a):
    a = np.clip(a * 255.0 + 0.5, 0, 255).astype(np.uint8)
    a[..., 3] = np.maximum(a[..., 3], 1)  # the importer repaints pixels with no alpha at all
    Image.fromarray(a, "RGBA").save(os.path.join(OUT, name + ".png"), optimize=True)
    print(name, a.shape, [round(float(c.mean()) / 255, 3) for c in np.moveaxis(a, 2, 0)])


if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    save("T_TurfBlades", blades())
    patches = 0.65 * noise(1, 9, slope=1.0) + 0.35 * noise(6, 40, slope=1.0)
    tufts = 0.5 * noise(10, 60, slope=0.6) + 0.5 * noise(50, 300, slope=0.5)
    streaks = 0.6 * noise(14, 90, stretch=26.0) + 0.4 * noise(60, 300, stretch=34.0)
    save("T_TurfNoise", np.dstack([patches, tufts, streaks, scuffs()]))
