"""Builds a football boot around the foot: a smooth last lofted over the toes and heel, a thin sole plate and studs."""
import numpy as np
from .mesh import Mesh, join, nearest, smoothstep, unit

ANKLE = np.array([2.4, 11.4])  # y and z of the crease the sections turn around
TIP = 15.9
STUDS = [(0.24, 12.0), (0.74, 11.2), (0.17, 8.2), (0.85, 7.6), (0.24, 4.4), (0.8, 3.8), (0.5, 9.4),
         (0.24, -2.6), (0.78, -2.6), (0.28, -6.6), (0.74, -6.6)]  # across the sole (0 inner edge, 1 outer edge) and y


def hull(points):
    """Convex outline of 2D points, counter-clockwise."""
    p = sorted(map(tuple, points))

    def chain(p):
        out = []
        for q in p:
            while len(out) > 1 and (out[-1][0] - out[-2][0]) * (q[1] - out[-2][1]) - (out[-1][1] - out[-2][1]) * (q[0] - out[-2][0]) <= 0:
                out.pop()
            out.append(q)
        return out[:-1]
    return np.array(chain(p) + chain(p[::-1]))


def reach(outline, centre, angles):
    """Distance from the centre to the outline in each direction (0 up, growing towards +x)."""
    a, b = outline - centre, np.roll(outline, -1, 0) - centre
    d = np.stack([np.sin(angles), np.cos(angles)], 1)
    e = b - a
    det = d[:, None, 0] * e[None, :, 1] - d[:, None, 1] * e[None, :, 0]
    det = np.where(np.abs(det) < 1e-9, 1e-9, det)
    t = (a[None, :, 0] * e[None, :, 1] - a[None, :, 1] * e[None, :, 0]) / det
    s = (a[None, :, 0] * d[:, None, 1] - a[None, :, 1] * d[:, None, 0]) / det
    return np.where((t > 0) & (s >= -1e-6) & (s <= 1 + 1e-6), t, 0).max(1)


def last(foot, rings, columns, thickness):
    """Rings of points around a left foot, from the opening round the heel to the toe."""
    turning = int(rings * 0.4)
    angles = np.arange(columns) * 2 * np.pi / columns - np.pi  # from the sole's middle, over the laces and back
    sections = [(ANKLE, a) for a in np.radians(np.linspace(13, 90, turning))]
    ends = ANKLE[0] + (TIP - 1.6 - ANKLE[0]) * np.linspace(0, 1, rings - turning + 1)[1:]
    sections += [(np.array([y, ANKLE[1]]), np.pi / 2) for y in ends]
    out = []
    for origin, a in sections:
        down, across = np.array([-np.cos(a), -np.sin(a)]), np.array([np.sin(a), -np.cos(a)])
        d = foot[:, 1:] - origin
        near = (np.abs(d @ across) < 0.5) & (d @ down > -1.5)
        outline = hull(np.stack([foot[near, 0], -(d[near] @ down)], 1))
        centre = (outline.max(0) + outline.min(0)) / 2
        r = reach(outline, centre, angles) + thickness
        x, up = centre[0] + r * np.sin(angles), centre[1] + r * np.cos(angles)
        out.append(np.c_[x, origin + up[:, None] * -down])
    base = out[-1]
    middle = base.mean(0)
    for s in (0.35, 0.65, 0.86, 0.97):
        ring = middle + (base - middle) * np.sqrt(1 - s * s)
        ring[:, 1] += s * (TIP - base[:, 1].mean())
        out.append(ring)
    return np.array(out)


def evened(G, foot, away, thickness, rounds=5):
    """Smooths the rings along and around the foot, keeping them clear of the skin."""
    for _ in range(rounds):
        G[1:-1] += 0.5 * ((G[:-2] + G[2:]) / 2 - G[1:-1])
        G += 0.4 * ((np.roll(G, 1, 1) + np.roll(G, -1, 1)) / 2 - G)
        flat = G.reshape(-1, 3)
        near = nearest(flat, foot)[0][:, 0]
        depth = thickness - ((flat - foot[near]) * away[near]).sum(1)
        flat += away[near] * np.clip(depth, 0, 1)[:, None]
    return G


def sole_height(y):
    return 1.0 + 1.0 * smoothstep(8, 17, y) + 0.25 * np.exp(-((y - 1) / 3) ** 2)


def boot(body, rings=22, columns=28, studs=True):
    """A left boot. Texture coordinates run around the foot (the laces in the middle) and from the opening to the toe."""
    bare = body.mesh
    foot = bare.keep(((bare.P[:, 2] < 18) & (bare.P[:, 0] > 0))[bare.T].all(1)).subdivide().subdivide()
    G = evened(last(foot.P, rings, columns, 0.42), foot.P, foot.normals(), 0.25)
    under = smoothstep(0.35, 0.75, -unit(G - G.mean(1, keepdims=True))[..., 2]) * smoothstep(5.0, 3.4, G[..., 2])
    G[..., 2] = G[..., 2] * (1 - under) + sole_height(G[..., 1]) * under
    # The collar turns in and down around the ankle.
    centre = G[0].mean(0)
    inside = [centre + (G[0] - centre) * k - [0, 0, d] for k, d in ((0.93, -0.1), (0.9, 0.5), (0.9, 2.0))]
    G = np.concatenate([np.array(inside)[::-1], G])
    n = len(G)
    girth = np.linalg.norm(np.diff(np.concatenate([G, G[:, :1]], 1), axis=1), axis=2)
    u = np.concatenate([np.zeros((n, 1)), np.cumsum(girth, 1)], 1)
    u = u / u[:, -1:] * 27.0
    v = np.concatenate([[0], np.cumsum(np.linalg.norm(np.diff(G, axis=0), axis=2).mean(1))])
    v -= v[3]
    P = np.concatenate([G, G[:, :1]], 1).reshape(-1, 3)
    i, j = np.meshgrid(np.arange(n - 1), np.arange(columns), indexing="ij")
    a, b = (i * (columns + 1) + j).ravel(), ((i + 1) * (columns + 1) + j).ravel()
    T = np.concatenate([np.stack([a, b, a + 1], 1), np.stack([a + 1, b, b + 1], 1)])
    tip = len(P)
    P = np.concatenate([P, [G[-1].mean(0) + [0, 0.05, 0]]])
    rim = (n - 1) * (columns + 1) + np.arange(columns)
    T = np.concatenate([T, np.stack([rim, np.full(columns, tip), rim + 1], 1)])
    uv = np.concatenate([np.stack([u, np.repeat(v[:, None], columns + 1, 1)], -1).reshape(-1, 2), [[13.5, v[-1] + 0.3]]])
    out = Mesh(P, T, {"uv": uv})
    out.F["stud"] = np.zeros(len(T), bool)
    if studs:
        out = join([out] + [stud(G[3:], across, y) for across, y in STUDS])
    out.A["sole"] = smoothstep(0.75, 0.55, out.P[:, 2] - sole_height(out.P[:, 1]))[:, None]
    near, distance = nearest(out.P, bare.P, 6)
    w = 1 / (distance + 0.3) ** 2
    out.A["W"] = (bare.A["W"][near] * w[..., None]).sum(1) / w.sum(1)[:, None]
    return out


def stud(G, across, y, sides=8):
    """A small cone under the sole."""
    low = G[(np.abs(G[..., 1] - y) < 1.2) & (G[..., 2] < 2.6)]
    x = low[:, 0].min() + 0.6 + across * (np.ptp(low[:, 0]) - 1.2)
    a = np.arange(sides) * 2 * np.pi / sides
    circle = np.stack([np.cos(a), np.sin(a), 0 * a], 1)
    P = np.concatenate([[x, y, sole_height(y) + 0.15] + circle * 0.85, [x, y, 0.0] + circle * 0.52, [[x, y, 0.0]]])
    k, l = np.arange(sides), (np.arange(sides) + 1) % sides
    T = np.concatenate([np.stack([k, l, k + sides], 1), np.stack([l, l + sides, k + sides], 1), np.stack([k + sides, l + sides, np.full(sides, 2 * sides)], 1)])
    return Mesh(P, T, {"uv": np.tile([[0.6, 16.0]], (len(P), 1))}, {"stud": np.ones(len(T), bool)})


def boots(body, panels, **detail):
    left = boot(body, **detail)
    right = Mesh(left.P * [-1, 1, 1], left.T[:, [0, 2, 1]], {"uv": left.A["uv"] * [-1, 1], "sole": left.A["sole"], "W": left.A["W"][:, mirror_bones(body.rig)]}, dict(left.F))
    for mesh, k in ((left, panels[0]), (right, panels[1])):
        mesh.F["panel"] = np.full(len(mesh.T), k)
    return join([left, right])


def mirror_bones(rig):
    swap = {"_l": "_r", "_r": "_l"}
    return [rig.index[n[:-2] + swap[n[-2:]]] if n[-2:] in swap else i for i, n in enumerate(rig.names)]
