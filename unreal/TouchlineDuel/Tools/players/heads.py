"""One face mesh, shaped into different people and moved onto the game's skeleton, at several levels of detail."""
import numpy as np
from . import store
from .faces import EYE, EYE_L, EYE_R, HEAD, FaceModel, by_texture
from .mesh import Mesh, closest_on_surface, smoothstep, unit
from .rig import collapse, rebind

# The material slots of the source mesh that are used, per level of detail. Teeth, saliva and tear lines never show.
PARTS = {0: {"head": 0, "eyes": (3, 4), "lashes": 6}, 2: {"head": 0, "eyes": (3, 4), "lashes": 6}, 3: {"head": 0, "eyes": (2, 3), "lashes": 5},
         4: {"head": 0, "eyes": (2, 3)}, 5: {"head": 0, "eyes": (2, 3)}}
LEVELS = (2, 3, 4, 5)
BONES = ("spine_05", "neck_01", "neck_02", "head")


def part(level, name):
    mesh, rig = store.load_mesh("SKM_Face", level)
    return mesh.keep(np.isin(mesh.F["slot"], PARTS[level][name])), rig


class Heads:
    def __init__(self, engine, game):
        self.game = game
        header, a = store.read("SKM_Face_0")
        self.points = a["points"].reshape(-1, 3).astype(float)
        self.model = FaceModel(engine, Mesh(self.points, np.zeros((0, 3), int)))
        self.ids = np.r_[0:HEAD, EYE_L:EYE_L + EYE, EYE_R:EYE_R + EYE]
        self.place = np.full(len(self.points), -1)
        self.place[self.ids] = np.arange(len(self.ids))
        self.skin, self.rig = part(0, "head")
        self.eyes = part(0, "eyes")[0]
        self.lids = self._lid_weights()
        self.strong = self._strong()
        self.levels = [self._level(level) for level in LEVELS]

    def _lid_weights(self):
        """How far each point of the full head follows the upper lids when they close."""
        share = np.zeros(len(self.rig.names))
        for i, name in enumerate(self.rig.names):
            if "EyelidUpperA" in name or "EyelashesUpperA" in name:
                share[i] = 1.0
            elif "EyelidUpperB" in name:
                share[i] = 0.45
        out = np.zeros(len(self.ids))
        out[self.place[self.skin.A["source"]]] = self.skin.A["W"] @ share
        return out

    def _strong(self):
        """What a year of training and more testosterone add to the average head: neck, jaw, brow and nose."""
        x, y, z = self.model.mean.T
        out = np.zeros((len(x), 3))
        front = smoothstep(2, 8, y)
        jaw = smoothstep(157, 152, z) * smoothstep(146, 150, z)
        out[:, 0] += 0.055 * x * jaw * (1 - 0.4 * front)
        out[:, 2] -= 0.35 * jaw * front
        out[:, 1] += 0.25 * jaw * front
        out[:, 1] += 0.28 * np.exp(-((z - 162.7) / 0.9) ** 2) * smoothstep(5.8, 4.0, np.abs(x)) * smoothstep(5, 8, y)
        nose = np.exp(-((z - 157.6) / 2.2) ** 2 - (x / 1.9) ** 2) * smoothstep(9.5, 11.5, y)
        out[:, 0] += 0.10 * x * nose
        out[:, 1] += 0.25 * nose
        neck = smoothstep(151, 147, z) * (1 - front * smoothstep(148, 150, z))
        out[:, :2] += 0.07 * np.stack([x, y + 1.5], 1) * neck[:, None]
        out[HEAD:] = 0
        return out

    def _level(self, level):
        """The parts of one level of detail with, for each point, the points of the full head it follows."""
        out = {}
        for name in PARTS[level]:
            mesh, rig = part(level, name)
            if name == "lashes":  # they keep their distance from the skin
                corners, weights, _ = closest_on_surface(mesh.P, self.points[:HEAD], self.skin.A["source"][self.skin.T])
            else:
                whole = self.skin if name == "head" else self.eyes
                corners, weights = np.zeros((len(mesh.P), 3), int), np.zeros((len(mesh.P), 3))
                for side in (0,) if name == "head" else (-1, 1):  # the two eyes share one texture
                    mine = np.ones(len(mesh.P), bool) if side == 0 else mesh.P[:, 0] * side > 0
                    piece = whole if side == 0 else whole.keep((whole.P[whole.T].mean(1)[:, 0]) * side > 0)
                    c, w = by_texture(mesh.A["uv"][mine], piece)
                    corners[mine], weights[mine] = piece.A["source"][c], w
            mesh.A["W"] = collapse(mesh.A["W"], rig, self.game, BONES)
            out[name] = (mesh, self.place[corners], weights)
        return out

    def droop(self, shape, degrees):
        """Lowers the upper lids of a head by turning them about the eyes."""
        shape = shape.copy()
        for k, side in ((0, 1), (1, -1)):
            eye = shape[HEAD + k * EYE:HEAD + (k + 1) * EYE]
            centre = (eye.min(0) + eye.max(0)) / 2
            turn = np.radians(degrees) * self.lids * (self.points[self.ids][:, 0] * side > 0)
            d = shape - centre
            shape[:, 1] = np.where(turn > 0, centre[1] + d[:, 1] * np.cos(turn) + d[:, 2] * np.sin(turn), shape[:, 1])
            shape[:, 2] = np.where(turn > 0, centre[2] + d[:, 2] * np.cos(turn) - d[:, 1] * np.sin(turn), shape[:, 2])
        return shape

    def normals(self, shape):
        full = Mesh(shape[:HEAD], self.skin.A["source"][self.skin.T])
        return np.r_[full.normals(), np.zeros((2 * EYE, 3))]

    def build(self, shape):
        """The head at every level of detail, on the game's bind pose: a dict of (mesh, normals) per level."""
        normals, before = self.normals(shape), self.points[self.ids]
        out = []
        for level in self.levels:
            parts = {}
            for name, (mesh, corners, weights) in level.items():
                m = mesh.copy()
                at = lambda values: (values[corners] * weights[..., None]).sum(1)
                m.P = at(shape) if name != "lashes" else m.P + at(shape - before)
                N = unit(at(normals)) if name == "head" else m.weld()[0].normals()[m.weld()[1]]
                ahead = m.copy()
                ahead.P = m.P + N
                rebind(m, self.rig, self.game)
                rebind(ahead, self.rig, self.game)
                parts[name] = (m, unit(ahead.P - m.P))
            out.append(parts)
        return out
