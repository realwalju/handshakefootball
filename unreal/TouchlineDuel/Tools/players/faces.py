"""Faces, drawn from the MetaHuman plugin's statistical model of real heads."""
import os
import struct
import numpy as np
from .mesh import Mesh, closest_on_surface

MODEL = os.path.join("Plugins", "MetaHuman", "MetaHumanCharacter", "Content", "Face", "IdentityTemplate", "rig_calibration_models", "geo_and_bindpose.pca")
JOINTS, HEAD, TEETH, EYE = 870, 24049, 4246, 770  # how the model orders its points
EYE_L, EYE_R = 28955, 29725  # where the eyes start in the full face mesh


def read_model(path):
    """The mean shape and, per region of the face, its modes of variation with the points they move and how much."""
    raw, at = open(path, "rb").read(), 0

    def number():
        nonlocal at
        at += 4
        return struct.unpack_from("<i", raw, at - 4)[0]

    def matrix(kind=np.float32):
        nonlocal at
        rows, columns = number(), number()
        at += rows * columns * 4
        return np.frombuffer(raw, kind, rows * columns, at - rows * columns * 4).reshape(columns, rows).T

    def text():
        nonlocal at
        size = number()
        at += size
        return raw[at - size:at].decode()

    number(), number()
    regions, count = [], number()
    mean = matrix().T
    for _ in range(count):
        name, modes, points, share = text(), matrix(), matrix(np.int32).ravel(), matrix().ravel()
        names = number()
        number()
        for _ in range(names):
            text()
        regions.append((name, modes, points, share))
    return mean, regions


def similarity(A, B):
    """The rotation, scale and shift that best lay points A on B, as a function."""
    a, b = A.mean(0), B.mean(0)
    U, S, V = np.linalg.svd((A - a).T @ (B - b))
    D = np.diag([1, 1, np.sign(np.linalg.det(U @ V))])
    R, scale = U @ D @ V, (S * np.diag(D)).sum() / ((A - a) ** 2).sum()
    return lambda X: (X - a) @ R * scale + b


class FaceModel:
    """Heads in the point order of the full MetaHuman face mesh: the skin first, then the two eyes."""

    def __init__(self, engine, full):
        mean, regions = read_model(os.path.join(engine, MODEL))
        keep = np.r_[JOINTS:JOINTS + HEAD, JOINTS + HEAD + TEETH:JOINTS + HEAD + TEETH + 2 * EYE]
        index = np.full(len(mean), -1)
        index[keep] = np.arange(len(keep))
        self.target = full.P[np.r_[0:HEAD, EYE_L:EYE_L + EYE, EYE_R:EYE_R + EYE]]
        lay = similarity(mean[JOINTS:JOINTS + HEAD][:, [0, 2, 1]], full.P[:HEAD])
        self.mean = lay(mean[keep][:, [0, 2, 1]])
        turn = lay(np.eye(3)[[0, 2, 1]]) - lay(np.zeros((1, 3)))  # the same change of axes for directions
        self.regions = []
        for name, modes, points, share in regions:
            mine = index[points] >= 0
            if not mine.any():
                continue
            M = modes.reshape(len(points), 3, -1)[mine]
            M = np.einsum("pic,ij->pjc", M, turn)
            w = share[mine]
            flat = M.reshape(-1, M.shape[2])
            weighted = flat * np.repeat(w, 3)[:, None]
            solve = np.linalg.solve(weighted.T @ flat + 0.02 * np.eye(flat.shape[1]), weighted.T)
            self.regions.append((name, index[points][mine], w[:, None], M, solve))

    def shape(self, codes):
        out = self.mean.copy()
        for (_, points, w, M, _), c in zip(self.regions, codes):
            out[points] += w * (M @ c)
        return out

    def codes(self, shape):
        """The model's description of a head."""
        d = shape - self.mean
        return [solve @ d[points].ravel() for _, points, _, _, solve in self.regions]

    def coherent(self, codes, rounds=8):
        """Makes regions that were drawn separately agree where they meet."""
        for _ in range(rounds):
            codes = self.codes(self.shape(codes))
        return codes

    def random(self, rng, spread):
        return [rng.normal(size=M.shape[2]) * spread for _, _, _, M, _ in self.regions]


def by_texture(points_uv, mesh):
    """For each texture coordinate, the corners and weights of the mesh point that has it."""
    flat = np.c_[mesh.A["uv"], np.zeros(len(mesh.P))]
    corners, weights, _ = closest_on_surface(np.c_[points_uv, np.zeros(len(points_uv))], flat, mesh.T)
    return corners, weights
