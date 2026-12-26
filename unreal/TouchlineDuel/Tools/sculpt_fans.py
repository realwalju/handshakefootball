# Sculpts the spectators into Saved/Fans, for make_crowd.py. Needs numpy.
#
# Each figure is a smooth union of simple shapes turned into triangles.
#   colors: skin, trousers, hair (trousers and hair together mean shoes), ambient occlusion
#   uv0:    position along the arm (0 body, 1 upper arm, 2 forearm) and along the leg (1 thigh, 2 calf)
#   uv1:    scarf or hat mask, unused
import json
import os
from collections import Counter
import numpy as np

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "Saved", "Fans")
STEP = 2.2  # cm between grid points
TOP, SKIN, TROUSERS, HAIR, SHOES, EXTRA = range(6)
SHOULDER, ARM = np.array((0.0, 19.0, 142.0)), np.array((0.0, 0.866, -0.5))
UPPER, FORE = 28.0, 26.0


def smoothstep(a, b, x):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


class Capsule:
    def __init__(self, part, a, b, ra, rb):
        self.part, self.a, self.b, self.ra, self.rb = part, np.array(a, float), np.array(b, float), ra, rb
        self.lo, self.hi = np.minimum(self.a, self.b) - max(ra, rb), np.maximum(self.a, self.b) + max(ra, rb)

    def dist(self, p):
        d = self.b - self.a
        t = np.clip((p - self.a) @ d / (d @ d), 0, 1)
        return np.linalg.norm(p - self.a - t[..., None] * d, axis=-1) - (self.ra + (self.rb - self.ra) * t)


class Ellipsoid:
    def __init__(self, part, c, r, cut=None):
        self.part, self.c, self.r, self.cut = part, np.array(c, float), np.array(r, float), cut  # cut: plane; the side its normal faces goes
        self.lo, self.hi = self.c - self.r, self.c + self.r

    def dist(self, p):
        q = (p - self.c) / self.r
        k0 = np.linalg.norm(q, axis=-1)
        d = k0 * (k0 - 1) / np.maximum(np.linalg.norm(q / self.r, axis=-1), 1e-6)
        if self.cut:
            n = np.array(self.cut[1], float)
            d = np.maximum(d, (p - np.array(self.cut[0], float)) @ (n / np.linalg.norm(n)))
        return d


def mirrored(make):
    return [make(1.0), make(-1.0)]


def person(woman=False, belly=0.0, hat=False, scarf=False):
    w = 0.9 if woman else 1.0
    s = [
        Ellipsoid(TOP, (0, 0, 127), (12.0, 19.5 * w, 21)),
        Ellipsoid(TOP, (1 + belly * 0.5, 0, 106), (11.5 + belly, 16.5 * w + belly * 0.6, 19)),
        Ellipsoid(TOP, (0, 0, 92), (12.0, 17.5, 11)),
        Capsule(SKIN, (0, 0, 144), (1.5, 0, 157), 5.6 * w, 5.2 * w),
        Ellipsoid(SKIN, (2, 0, 166), (9.6, 7.6, 11.4)),
        Ellipsoid(SKIN, (4.6, 0, 159), (6.4, 5.4, 5.6)),
        Ellipsoid(SKIN, (11.6, 0, 164), (2.0, 1.3, 2.4)),
    ]
    s += mirrored(lambda k: Capsule(TOP, (0, 10 * k, 144), (0, 17 * k * w, 142), 6.5, 6.8))
    s += mirrored(lambda k: Ellipsoid(SKIN, (1, 7.9 * k, 165), (2.2, 1.1, 3.0)))
    if woman:
        s += mirrored(lambda k: Ellipsoid(TOP, (8.5, 7 * k, 126), (5.5, 6.5, 6.5)))
    # Hairline: from the forehead down to the nape.
    s.append(Ellipsoid(HAIR, (0.6, 0, 168.6), (11.0, 8.9, 10.8), cut=((8.5, 0, 172.5), (0.75, 0, -0.62))))
    if woman:
        s.append(Capsule(HAIR, (-5, 0, 166), (-8, 0, 140), 7.6, 5.0))
        s += mirrored(lambda k: Capsule(HAIR, (-1, 7 * k, 166), (-3, 8 * k, 146), 3.2, 2.4))
    for k in (1.0, -1.0):
        side = np.array((1, k, 1))
        shoulder, a = SHOULDER * side, ARM * side
        elbow, wrist = shoulder + a * UPPER, shoulder + a * (UPPER + FORE)
        s += [Capsule(TOP, shoulder, elbow, 5.9, 4.9), Capsule(TOP, elbow, wrist, 4.9, 3.9),
              Capsule(SKIN, wrist, wrist + a * 9, 3.0, 3.0), Ellipsoid(SKIN, wrist + a * 10, (4.0, 5.5, 4.6)),
              Capsule(TROUSERS, (0, 9 * k, 88), (0.5, 10 * k, 49), 9.2, 6.6), Capsule(TROUSERS, (0.5, 10 * k, 49), (0, 10.5 * k, 10), 6.6, 5.4),
              Capsule(SHOES, (-2, 10.5 * k, 4.6), (14, 11.5 * k, 3.6), 4.7, 3.7)]
    if hat:
        s += [Ellipsoid(EXTRA, (0.8, 0, 169.5), (11.8, 9.6, 11.2), cut=((0, 0, 170.5), (0, 0, -1.0))),
              Ellipsoid(EXTRA, (13, 0, 171), (8, 7, 1.7))]
    if scarf:
        turn = np.arange(10) * np.pi / 5
        ring = np.stack([11.5 * np.cos(turn) - 0.5, 12.5 * np.sin(turn), 149.5 - 2.5 * np.cos(turn)], 1)
        s += [Capsule(EXTRA, ring[i], ring[(i + 1) % 10], 3.6, 3.6) for i in range(10)]
        s += [Capsule(EXTRA, (12.5, 5, 146), (14.0 + belly, 6, 112), 3.6, 4.4), Capsule(EXTRA, (12.5, -4, 146), (14.0 + belly, -5.5, 120), 3.6, 4.4)]
    return s


def blend(a, b, k):
    h = np.maximum(k - np.abs(a - b), 0) / k
    return np.minimum(a, b) - h * h * k * 0.25


def parts(shapes, p):
    """Distance to each part. Shapes of one part melt into each other."""
    d = np.full(p.shape[:-1] + (6,), 99.0)
    for s in shapes:
        d[..., s.part] = blend(d[..., s.part], s.dist(p), 5.0)
    return d


def value(shapes, p):
    """Distance to the whole figure; parts meet in a tighter crease."""
    d = parts(shapes, p)
    total = d[..., 0]
    for i in range(1, 6):
        total = blend(total, d[..., i], 1.6)
    return total


def gradient(shapes, p, e=0.5):
    g = np.stack([value(shapes, p + e * axis) - value(shapes, p - e * axis) for axis in np.eye(3)], -1)
    return g / np.maximum(np.linalg.norm(g, axis=-1, keepdims=True), 1e-6)


def surface(shapes):
    """Naive surface nets."""
    lo = np.min([s.lo for s in shapes], 0) - 2 * STEP
    size = ((np.max([s.hi for s in shapes], 0) + 2 * STEP - lo) / STEP).astype(int) + 1
    grid = value(shapes, lo + STEP * np.stack(np.meshgrid(*(np.arange(n) for n in size), indexing="ij"), -1))
    corners = np.array([(c & 1, c >> 1 & 1, c >> 2) for c in range(8)])
    v = np.stack([grid[c[0]:size[0] - 1 + c[0], c[1]:size[1] - 1 + c[1], c[2]:size[2] - 1 + c[2]] for c in corners], -1)
    cells = np.argwhere((v.min(-1) < 0) & (v.max(-1) >= 0))
    v = v[tuple(cells.T)]
    total, count = np.zeros((len(cells), 3)), np.zeros(len(cells))
    for a in range(8):
        for axis in (1, 2, 4):
            if a & axis:
                continue
            crosses = (v[:, a] < 0) != (v[:, a | axis] < 0)
            t = np.where(crosses, v[:, a] / np.where(crosses, v[:, a] - v[:, a | axis], 1), 0)
            total += np.where(crosses[:, None], corners[a] + t[:, None] * (corners[a | axis] - corners[a]), 0)
            count += crosses
    points = lo + STEP * (cells + total / count[:, None])
    number = {tuple(c): i for i, c in enumerate(cells.tolist())}
    triangles = []
    for c in cells.tolist():
        for axis in range(3):
            u, w = np.eye(3, dtype=int)[(axis + 1) % 3], np.eye(3, dtype=int)[(axis + 2) % 3]
            if (grid[tuple(c)] < 0) != (grid[tuple(c + np.eye(3, dtype=int)[axis])] < 0):
                a, b, d, e = (number[tuple((c - q).tolist())] for q in (0 * u, u, u + w, w))
                triangles += [(a, b, d), (a, d, e)]
    return points, triangles


def split_pinches(points, triangles):
    """Where surfaces only just touch, an edge can have more than two triangles; Unreal wants those separate."""
    sides = lambda t: [frozenset((t[i], t[(i + 1) % 3])) for i in range(3)]
    count = Counter(e for t in triangles for e in sides(t))
    points = list(points)
    for n, t in enumerate(triangles):
        if any(count[e] > 2 for e in sides(t)):
            triangles[n] = (len(points), len(points) + 1, len(points) + 2)
            points += [points[i] for i in t]
    return np.array(points), triangles


def sculpt(name, **look):
    shapes = person(**look)
    p, triangles = split_pinches(*surface(shapes))
    p -= gradient(shapes, p) * np.clip(value(shapes, p), -1.5, 1.5)[:, None]
    n = gradient(shapes, p)
    d = parts(shapes, p)

    def mask(*chosen):
        others = [i for i in range(6) if i not in chosen]
        return np.clip(0.5 + (d[:, others].min(1) - d[:, list(chosen)].min(1)) / STEP, 0, 1)

    occlusion = 1.0 - sum(weight * np.maximum(0, reach - value(shapes, p + n * reach)) for reach, weight in ((3, 0.06), (8, 0.035), (18, 0.018)))
    q = p * (1, 0, 1) + np.abs(p) * (0, 1, 0)
    on_arm = (q[:, 1] > 15.5) & (q[:, 2] > 142 - 0.62 * (q[:, 1] - 13) - 9.5)
    t = (q - SHOULDER) @ ARM
    arm = np.where(on_arm, smoothstep(-4, 5, t), 0)
    leg = np.where(arm > 0, 0, smoothstep(95, 80, p[:, 2]))
    colors = np.stack([mask(SKIN), mask(TROUSERS, SHOES), mask(HAIR, SHOES), np.clip(occlusion, 0.15, 1)], 1)
    uv0 = np.stack([arm * (1 + smoothstep(UPPER - 5, UPPER + 5, t)), leg * (1 + smoothstep(55, 43, p[:, 2]))], 1)
    uv1 = np.stack([mask(EXTRA), np.zeros(len(p))], 1)
    data = {key: np.round(a, 3).tolist() for key, a in (("points", p), ("normals", n), ("colors", colors), ("uv0", uv0), ("uv1", uv1))}
    data["triangles"] = triangles
    with open(os.path.join(OUT, name + ".json"), "w") as f:
        json.dump(data, f)
    print(name, len(p), "points", len(triangles), "triangles")


os.makedirs(OUT, exist_ok=True)
sculpt("man")
sculpt("woman", woman=True)
sculpt("cap", belly=4.0, hat=True)
sculpt("scarf", scarf=True)
