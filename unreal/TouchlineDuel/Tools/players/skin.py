"""Skin textures for any tone, and a map of the face: hairline, beard line and eyebrows."""
import numpy as np
from .bake import blurred, cover, distance, fill, relief
from .faces import HEAD
from .mesh import smoothstep
from .textures import load, noise, save

SIZE = 1024
REACH = 8.0  # cm that the distances in the face map span, from -4 to 4

# Heights in cm on the average head for angles from the front (0) to the back (180).
HAIRLINE = ((0, 20, 34, 42, 50, 58, 65, 68, 71, 79, 82, 88, 99, 106, 115, 130, 180), (167.3, 167.5, 167.9, 166.9, 164.6, 162.2, 160.8, 159.5, 157.3, 157.3, 160.5, 162.4, 162.2, 159.5, 155.5, 152.4, 151.2))
BEARD_TOP = ((0, 9, 15, 24, 34, 45, 58, 66, 69, 79, 83, 180), (155.5, 155.7, 155.5, 154.6, 153.6, 153.6, 155.0, 157.0, 160.0, 160.0, 150.0, 140.0))
BEARD_LOW = ((0, 30, 50, 65, 75, 84), (147.4, 147.5, 148.6, 150.6, 152.6, 156.0))
# Middle of the brow and half its height, along the distance from the nose.
BROW = ((1.0, 1.6, 2.6, 3.8, 4.8, 5.6), (162.15, 162.35, 162.75, 163.1, 162.75, 162.05), (0.30, 0.42, 0.44, 0.36, 0.22, 0.06))


def around(P):
    """Angle about the head from the front, in degrees, and height."""
    return np.degrees(np.arctan2(np.abs(P[..., 0]), P[..., 1] - 1.0)), P[..., 2]


class FaceMap:
    """Fields over the head's texture, measured on the average head."""

    def __init__(self, heads):
        mean, skin = heads.model.mean[:HEAD], heads.skin
        owner, where = cover(skin.A["uv"], skin.T, SIZE)
        self.covered = owner >= 0
        self.P = np.full((SIZE, SIZE, 3), 0.0)
        corners = heads.place[skin.A["source"][skin.T[owner[self.covered]]]]
        self.P[self.covered] = (mean[corners] * where[self.covered][..., None]).sum(1)
        self.P = fill(self.P, self.covered, 16)
        self.known = fill(self.covered[..., None] * 1.0, self.covered, 16)[..., 0] > 0
        self.lips = smoothstep(0.35, 0.65, blurred(load("T_HeadLOD3_Specular")[..., 2], 1)) * (self.P[..., 1] > 8)
        angle, height = around(self.P)
        inside = np.abs(self.P[..., 0]) < 8.6  # leaves out the ears
        step = [np.linalg.norm(np.roll(self.P, -1, axis) - self.P, axis=2) for axis in (0, 1)]
        self.scale = np.clip(blurred(np.minimum(step[0], step[1]), 3), 0.015, 0.08)  # cm per pixel
        self.hair = np.maximum(self.signed(height > np.interp(angle, *HAIRLINE)), (height - 168.4) * 3)
        mouth = blurred((self.lips > 0.2) * 1.0, 3) > 0.35
        below = (np.abs(self.P[..., 0]) < 1.5) & (height < 152.6) & (height > 151.7) & (np.abs(self.P[..., 0]) > 0.5)
        self.beard = self.signed((height < np.interp(angle, *BEARD_TOP)) & (height > np.interp(angle, *BEARD_LOW)) & ~mouth & ~below & inside & (self.P[..., 1] > -0.6))
        self.angle = angle
        self.brows = self._brows()

    def signed(self, mask):
        """Distance in cm to the edge of a region, positive inside."""
        edge = np.zeros_like(mask)
        for axis in (0, 1):
            edge |= (mask != np.roll(mask, 1, axis)) & self.known & np.roll(self.known, 1, axis)
        return np.where(mask, 1, -1) * distance(edge) * self.scale

    def _brows(self):
        """Hundreds of short hairs, upright near the nose and lying flat towards the temple."""
        rng = np.random.default_rng(11)
        out = np.zeros((SIZE, SIZE))
        x, z = np.abs(self.P[..., 0]), self.P[..., 2]
        near = np.nonzero((x < 7) & (np.abs(z - 162.7) < 1.8) & (self.P[..., 1] > 4) & self.covered)
        q = np.stack([x[near], z[near]], 1)
        left = self.P[..., 0][near] > 0
        cover_ = np.zeros(len(q))
        for side in (left, ~left):
            for _ in range(430):
                s = 1.0 + 4.5 * rng.beta(1.15, 1.35)
                middle, half = np.interp(s, BROW[0], BROW[1]), np.interp(s, BROW[0], BROW[2])
                root = np.array([s, middle + half * rng.uniform(-1, 0.8)])
                lean = np.radians(np.interp(s, (1.0, 1.8, 3.5, 5.5), (82, 48, 18, -18)) + rng.normal(0, 9) - 22 * (root[1] - middle) / max(half, 0.1))
                length, bend = rng.uniform(0.35, 0.75), np.radians(rng.uniform(-25, -8))
                for k in range(3):  # three straight pieces
                    way = np.array([np.cos(lean + bend * k), np.sin(lean + bend * k)])
                    d = q[side] - root
                    t = np.clip(d @ way, 0, length / 3)
                    off = np.linalg.norm(d - t[:, None] * way, axis=1)
                    width = 0.030 * (1 - 0.25 * k)
                    cover_[side] = np.maximum(cover_[side], smoothstep(width + 0.022, width - 0.012, off) * (1 - 0.2 * k))
                    root = root + way * length / 3
        soft = np.interp(q[:, 0], BROW[0], BROW[1]), np.interp(q[:, 0], BROW[0], BROW[2])
        shade = np.exp(-((q[:, 1] - soft[0]) / np.maximum(soft[1], 0.05)) ** 2) * smoothstep(0.7, 1.7, q[:, 0]) * smoothstep(5.9, 4.8, q[:, 0])
        out[near] = np.clip(np.maximum(cover_, 0.55 * shade), 0, 1)
        return out

    def at(self, field, uv):
        """A field at texture coordinates."""
        x, y = np.clip(uv[:, 0] * SIZE - 0.5, 0, SIZE - 1.001), np.clip(uv[:, 1] * SIZE - 0.5, 0, SIZE - 1.001)
        ix, iy = x.astype(int), y.astype(int)
        fx, fy = x - ix, y - iy
        return (field[iy, ix] * (1 - fx) + field[iy, ix + 1] * fx) * (1 - fy) + (field[iy + 1, ix] * (1 - fx) + field[iy + 1, ix + 1] * fx) * fy

    def save(self):
        spread = lambda field: fill(np.clip(field / REACH + 0.5, 0, 1)[..., None], self.known, 4)[..., 0]
        save("T_Face", np.dstack([spread(self.hair), spread(self.beard), np.clip(self.angle / 90, 0, 1), self.brows]))


def linear(image):
    return np.where(image <= 0.04045, image / 12.92, ((image + 0.055) / 1.055) ** 2.4)


def encoded(image):
    return np.where(image <= 0.0031308, image * 12.92, 1.055 * np.maximum(image, 1e-9) ** (1 / 2.4) - 0.055)


def variation(name, lowest, highest):
    """How much darker or redder each spot is than the average skin around it, with half meaning the same."""
    colour = linear(load(name, SIZE))
    ratio = colour / np.median(colour.reshape(-1, 3), 0)
    broad = np.dstack([blurred(np.clip(ratio[..., i], lowest, highest), 60) for i in range(3)])
    return np.clip(ratio / broad ** 0.6, lowest, highest) / 2


def skin_maps(face):
    """The head in the left half and the body in the right half."""
    head, body = variation("T_HeadLOD1_BaseColor", 0.3, 1.9), variation("T_Body_BaseColor", 0.5, 1.6)
    save("T_Skin_D", encoded(np.hstack([head, body])))
    save("T_Skin_N", np.hstack([load("T_HeadLOD1_Normal"), load("T_Body_Normal", 2048)]))
    shine = [load(name, SIZE) for name in ("T_HeadLOD3_Specular", "T_Body_Specular")]
    cavity = np.hstack([np.where(face.lips[..., None] > 0.5, 0.8, shine[0])[..., 0], shine[1][..., 0] / 0.75])
    rough = np.hstack([shine[0][..., 1], shine[1][..., 1]])
    save("T_Skin_M", np.dstack([cavity, rough, np.hstack([face.lips, 0 * face.lips])]))


def strands(size=512, across=46):
    """A tile of hair seen from its tips: how high each spot reaches, a shade per hair, and locks of hair."""
    rng = np.random.default_rng(5)
    y, x = np.mgrid[:size, :size] / size

    def cells(count, seed):
        """Distance to the nearest of scattered points, and which one."""
        r = np.random.default_rng(seed)
        jitter = r.uniform(0.1, 0.9, (count, count, 2))
        cx, cy = (x * count).astype(int), (y * count).astype(int)
        best, who = np.full(x.shape, 9.0), np.zeros(x.shape, int)
        for dy in (-1, 0, 1):
            for dx in (-1, 0, 1):
                ix, iy = (cx + dx) % count, (cy + dy) % count
                d = np.hypot(cx + dx + jitter[iy, ix, 0] - x * count, cy + dy + jitter[iy, ix, 1] - y * count)
                win = d < best
                best[win], who[win] = d[win], (iy * count + ix)[win]
        return best, who

    fine, which = cells(across, 1)
    lock, group = cells(9, 2)
    reach = rng.uniform(0.55, 1.0, across * across)[which]
    height = reach * np.sqrt(np.clip(1 - (fine / 0.75) ** 2, 0, 1))
    locks = rng.uniform(0.7, 1.0, 81)[group] * np.clip(1.15 - lock * 0.75, 0, 1)
    shade = rng.uniform(0, 1, across * across)[which]
    save("T_Hair", np.dstack([height, shade, locks, load("T_Eyelashes_S_Fine_Coverage", size)[..., 0]]))


def eye(size=512, iris=0.156):
    """The eyeball seen from the front: veined white, and an iris whose colour the material adds where alpha is set."""
    y, x = (np.mgrid[:size, :size] + 0.5) / size - 0.5
    r = np.hypot(x, y)
    white = linear(load("T_EyeSclera_D", size)) * np.array([0.62, 0.62, 0.60])
    source = linear(load("T_Iris001_01_D"))[..., 1]
    zoom = lambda q: np.clip((q / iris * 0.47 + 0.5) * 1024, 0, 1023).astype(int)
    fibres = np.clip(source[zoom(y), zoom(x)] / 0.055, 0, 2.5) * 0.4
    fibres *= smoothstep(iris * 1.02, iris * 0.8, r) * 0.85 + 0.15
    inside = smoothstep(iris * 1.06, iris * 0.96, r)[..., None]
    save("T_Eye", np.dstack([encoded(white * (1 - inside) + fibres[..., None] * inside), inside]))


def paint(face):
    face.save()
    skin_maps(face)
    strands()
    eye()
