"""Files shared with the editor script: raw arrays, each with a small JSON description."""
import json
import os
import numpy as np
from .mesh import Mesh
from .rig import Rig, dense, strongest

folder = "."  # set by __main__


def read(name):
    with open(os.path.join(folder, name + ".json")) as file:
        header = json.load(file)
    raw = open(os.path.join(folder, name + ".bin"), "rb").read()
    return header, {k: np.frombuffer(raw, {"f": np.float32, "i": np.int32, "d": np.float64}[kind], count, start)
                    for k, (kind, count, start) in header["arrays"].items()}


def write(name, header, **arrays):
    header["arrays"] = {}
    with open(os.path.join(folder, name + ".bin"), "wb") as out:
        for key, values in arrays.items():
            kind = "f" if np.issubdtype(np.asarray(values).dtype, np.floating) else "i"
            raw = np.ascontiguousarray(values, np.float32 if kind == "f" else np.int32)
            header["arrays"][key] = [kind, raw.size, out.tell()]
            out.write(raw.tobytes())
    with open(os.path.join(folder, name + ".json"), "w") as out:
        json.dump(header, out)


def load_mesh(name, lod=0):
    """A source mesh, split along its texture seams, and its rig. W holds weights for every bone of that rig, source the original point."""
    header, a = read("%s_%d" % (name, lod))
    rig = Rig(header["bones"], header["parents"], a["frames"].reshape(-1, 4, 4))
    P, T, UV = a["points"].reshape(-1, 3), a["triangles"].reshape(-1, 3), a["uvs"].reshape(-1, 3, 2)
    W = np.zeros((len(P), len(rig.names)))
    np.add.at(W, (a["owner"], a["bone"]), a["share"])
    W /= np.maximum(W.sum(1, keepdims=True), 1e-9)
    key = np.c_[T.reshape(-1), np.round(UV.reshape(-1, 2) * 65536)].astype(np.int64)
    _, first, inverse = np.unique(key, axis=0, return_index=True, return_inverse=True)
    v = T.reshape(-1)[first]
    return Mesh(P[v], inverse.reshape(-1, 3), {"uv": UV.reshape(-1, 2)[first].astype(float), "W": W[v], "source": v}, {"slot": a["slot"].copy()}), rig


def save_section(name, mesh, normals, slot):
    """One material's part of a player at one level of detail."""
    bone, share = strongest(mesh.A["W"])
    more = {"extra": mesh.A["extra"]} if "extra" in mesh.A else {}
    write(name, {"slot": slot}, points=mesh.P, normals=normals, uvs=mesh.A["uv"], triangles=mesh.T, bone=bone, share=share, **more)
