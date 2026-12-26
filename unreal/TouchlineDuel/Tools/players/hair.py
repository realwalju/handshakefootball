"""Hair and beards as shells: copies of the scalp at growing height, each showing only the hairs that reach it."""
import numpy as np
from .mesh import Mesh, join, smoothstep, unit
from .skin import around

SOLID, LASH = 2.0, 3.0  # special densities: no gaps between hairs, and eyelashes, which have a picture of their own
CROWN = np.array([0.0, 1.0, 160.0])  # middle of the average head


def flat(P, tile):
    """The scalp laid flat from the crown, in tiles of hair. tile is the size of one, across and along the head."""
    d = unit(P - CROWN)
    away = np.arccos(np.clip(d[:, 2], -1, 1)) * 9.5
    side = unit(np.c_[d[:, 0], d[:, 1], np.full(len(d), 1e-6)])
    return np.stack([side[:, 0] * away / tile[0], side[:, 1] * away / tile[1]], 1)


class Cut:
    """What a hairstyle needs to know about each point of the scalp, in average-head measures."""

    def __init__(self, P, edge):
        self.P, self.edge = P, edge
        self.angle, self.height = around(P)
        self.top = smoothstep(163.8, 167.8, self.height)
        self.front = smoothstep(60, 15, self.angle) * smoothstep(163, 166, self.height)
        self.back = smoothstep(100, 150, self.angle)

    def fade(self, low, high):
        """Thickness that grows from low at the ears and neck to high on top."""
        sides = smoothstep(154, 163.5, self.height)
        return low * (0.35 + 0.65 * sides) + (high - low) * self.top

    def comb(self, x, y, z):
        return np.tile(np.array([x, y, z], float), (len(self.P), 1))


# Each style gives, per point: thickness in cm, the way the hair is combed (cm from root to tip), and the size of a tile of hair in cm.
def buzz(c):
    return c.fade(0.28, 0.45), c.comb(0, 0.1, 0), (4, 4)


def crew(c):
    return c.fade(0.4, 1.7) + 0.5 * c.front, c.comb(0, 0.35, 0.2) * c.top[:, None], (5, 5)


def crop(c):
    return c.fade(0.45, 2.3), c.comb(0.3, 2.0, -0.4) * c.top[:, None], (7, 11)


def swept(c):
    return c.fade(0.6, 2.4) + 1.3 * c.front, c.comb(0, -3.2, 0.6) * (0.35 + 0.65 * c.top)[:, None], (6, 14)


def parted(c):
    side = np.where(c.P[:, 0] > 3.4, 1.0, -1.0)
    line = 1 - 0.75 * np.exp(-((c.P[:, 0] - 3.4) / 0.5) ** 2) * c.top
    return c.fade(0.5, 1.9) * line + 0.6 * c.front, np.stack([1.3 * side, 0.4 * np.ones_like(side), -0.4 * np.ones_like(side)], 1) * c.top[:, None], (13, 7)


def afro(c):
    ball = np.linalg.norm((c.P - [0, 0.2, 163.5]) / [1.0, 1.02, 1.0], axis=1)
    return np.clip(13.4 - ball, 0.6, 7) * smoothstep(-0.1, 1.6, c.edge), c.comb(0, 0, 0), (9, 9)


def curls(c):
    return c.fade(0.45, 3.4) + 0.4 * c.front, c.comb(0, 0.8, 0) * c.top[:, None], (13, 13)


def twists(c):
    return c.fade(0.5, 4.2), c.comb(0, 0.9, -0.5) * c.top[:, None], (24, 24)


def tied(c):
    return 0.55 + 0.75 * c.top, c.comb(0, -2.6, 1.4), (6, 16)


def flowing(c):
    down = np.stack([0.7 * np.sign(c.P[:, 0]), -1.6 - 1.2 * c.back, -3.2 * (1 - c.top) - 1.2 * c.back], 1)
    return 1.3 + 0.9 * c.top + 0.9 * c.back * (1 - c.top), down, (7, 15)


STYLES = {f.__name__: f for f in (buzz, crew, crop, swept, parted, afro, curls, twists, tied, flowing)}


def shells(root, normals, thick, comb, uv, density, layers, solid):
    """Copies of the root surface from the skin to the tips of the hair."""
    comb = comb - np.minimum((comb * normals).sum(1, keepdims=True), 0) * normals  # never into the head
    out, shapes = [], []
    for k in range(layers):
        s = (k + 0.5) / layers if layers > 1 else 0.72
        m = Mesh(root.P + normals * (0.04 + thick * s)[:, None] + comb * s ** 1.4, root.T, {"W": root.A["W"], "uv": uv})
        m.A["extra"] = np.stack([np.full(len(m.P), s), np.full(len(m.P), SOLID) if solid else density], 1)
        out.append(m)
        shapes.append(unit(normals * 0.5 + m.normals() * 0.5))
    return join(out), np.concatenate(shapes)


def grow(head, normals, face, style, layers, recede=0.0, thicker=1.0):
    """A head of hair on one level of detail of a head."""
    uv = head.A["uv"]
    P = np.stack([face.at(face.P[..., i], uv) for i in range(3)], 1)
    edge = face.at(face.hair, uv)
    angle, _ = around(P)
    edge = edge - recede * smoothstep(75, 20, angle) * (1 + 0.6 * np.exp(-((angle - 38) / 14) ** 2))
    root, keep = cropped(head, edge > (-0.4 if layers > 1 else 0.25))
    cut = Cut(P[keep], edge[keep])
    thick, comb, tile = STYLES[style](cut)
    thick = thick * thicker * smoothstep(-0.3, 1.7, cut.edge)
    return shells(root, normals[keep], thick, comb, flat(P[keep], tile), smoothstep(-0.4, 1.2, cut.edge), layers, layers == 1)


def beard(head, normals, face, thick, layers, reach=90.0):
    """A full beard, or with a smaller reach (degrees from the front) one on the chin only."""
    uv = head.A["uv"]
    P = np.stack([face.at(face.P[..., i], uv) for i in range(3)], 1)
    angle, height = around(P)
    edge = np.minimum(face.at(face.beard, uv), (reach - angle) * 0.12)
    root, keep = cropped(head, edge > (-0.35 if layers > 1 else 0.2))
    edge, height = edge[keep], height[keep]
    cm = thick * smoothstep(-0.35, 2.0, edge) * np.interp(height, (147, 150, 154, 158), (1.0, 1.25, 0.6, 0.35))
    comb = np.tile([0.0, 0.1, -0.5 * thick], (len(cm), 1))
    return shells(root, normals[keep], cm, comb, flat(P[keep], (4, 5)), smoothstep(-0.35, 1.6, edge), layers, layers == 1)


def bun(head, normals, face, segments=14):
    """A knot of hair at the back of the head."""
    a, b = np.meshgrid(np.linspace(0, np.pi, segments // 2 + 1), np.linspace(0, 2 * np.pi, segments + 1), indexing="ij")
    ball = np.stack([np.sin(a) * np.cos(b), np.sin(a) * np.sin(b), np.cos(a)], -1).reshape(-1, 3)
    n, i = segments + 1, np.arange((segments // 2) * (segments + 1)).reshape(-1, segments + 1)[:, :-1].ravel()
    T = np.r_[np.stack([i, i + n, i + 1], 1), np.stack([i + 1, i + n, i + n + 1], 1)]
    back = head.P[(head.P[:, 2] > np.quantile(head.P[:, 2], 0.8))]
    centre = np.array([0, back[:, 1].min() - 0.6, head.P[:, 2].max() - 6.5])
    W = np.tile(head.A["W"][head.P[:, 2].argmax()], (len(ball), 1))
    m = Mesh(centre + ball * [2.5, 2.2, 2.3], T, {"W": W, "uv": np.stack([a.ravel() * 0.5, b.ravel() * 0.6], 1), "extra": np.tile([0.8, SOLID], (len(ball), 1))})
    return m, ball


def lashes(mesh, normals):
    """The eyelash strips, as part of the hair."""
    mesh.A["extra"] = np.tile([0.3, LASH], (len(mesh.P), 1))
    return Mesh(mesh.P, mesh.T, {k: mesh.A[k] for k in ("W", "uv", "extra")}), normals


def cropped(mesh, inside):
    """The triangles with any corner inside, and which points they kept."""
    index = np.unique(mesh.T[inside[mesh.T].any(1)])
    return mesh.keep(inside[mesh.T].any(1)), index
