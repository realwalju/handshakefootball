"""Moves MetaHuman meshes onto the UEFN mannequin's skeleton: bind pose, proportions and bone weights."""
import numpy as np
from .mesh import unit

# The joint each bone points at, used to match bone lengths.
CHILD = {"pelvis": "spine_01", "spine_01": "spine_02", "spine_02": "spine_03", "spine_03": "spine_04", "spine_04": "spine_05",
         "spine_05": "neck_01", "neck_01": "neck_02", "neck_02": "head"}
for _s in "lr":
    CHILD.update({f"{a}_{_s}": f"{b}_{_s}" for a, b in (
        ("clavicle", "upperarm"), ("upperarm", "lowerarm"), ("lowerarm", "hand"), ("thigh", "calf"), ("calf", "foot"), ("foot", "ball"),
        ("thumb_01", "thumb_02"), ("thumb_02", "thumb_03"))})
    for _f in ("index", "middle", "ring", "pinky"):
        CHILD.update({f"{_f}_metacarpal_{_s}": f"{_f}_01_{_s}", f"{_f}_01_{_s}": f"{_f}_02_{_s}", f"{_f}_02_{_s}": f"{_f}_03_{_s}"})

# Bones that carry the twist of a limb: (bone, twist bones with their place along it from joint to joint).
TWIST = [("upperarm", [("upperarm_twist_01", 0.0), ("upperarm_twist_02", 0.5), ("upperarm", 1.0)]),
         ("lowerarm", [("lowerarm", 0.0), ("lowerarm_twist_02", 0.43), ("lowerarm_twist_01", 0.8)]),
         ("thigh", [("thigh", 0.0), ("thigh_twist_01", 0.55), ("thigh", 1.0)]),
         ("calf", [("calf", 0.0), ("calf_twist_02", 0.44), ("calf_twist_01", 0.84)])]


class Rig:
    """Bone names, parents and bind-pose matrices (rows are the bone's axes, last row its position)."""

    def __init__(self, names, parents, world):
        self.names, self.parents, self.world = [str(n) for n in names], np.asarray(parents), np.asarray(world, float)
        self.index = {n: i for i, n in enumerate(self.names)}

    def at(self, bone):
        return self.world[self.index[bone]][3, :3]


def dense(indices, weights, bones):
    """Per-vertex weight lists as one (points, bones) table."""
    table = np.zeros((len(indices), bones), np.float64)
    np.add.at(table, (np.arange(len(indices))[:, None], indices), weights)
    return table / np.maximum(table.sum(1, keepdims=True), 1e-9)


def collapse(table, source, target, allowed=None):
    """Gives the weight of bones the target lacks to their nearest ancestor that it has."""
    out = np.zeros((len(table), len(target.names)))
    for i in np.nonzero(table.any(0))[0]:
        b = i
        while source.names[b] not in target.index or (allowed is not None and source.names[b] not in allowed):
            b = source.parents[b]
        out[:, target.index[source.names[b]]] += table[:, i]
    return out


def main_bones(target):
    """The bones that shape the body, without twist, IK and prop bones."""
    return {n for n in target.names if n in CHILD or n in ("hand_l", "hand_r", "ball_l", "ball_r", "head", "index_03_l", "index_03_r")
            or n[:-2] in ("thumb_03", "middle_03", "ring_03", "pinky_03")}


def rebind(mesh, source, target):
    """Moves a mesh whose weights W are on the target's main bones from the source's bind pose to the target's."""
    W, P = mesh.A["W"], np.c_[mesh.P, np.ones(len(mesh.P))]
    out = np.zeros_like(mesh.P)
    for b in np.nonzero(W.any(0))[0]:
        name = target.names[b]
        S, D = source.world[source.index[name]], target.world[b]
        local = P @ np.linalg.inv(S)
        child = CHILD.get(name)
        if child:
            a = np.append(source.at(child), 1) @ np.linalg.inv(S)
            c = np.append(target.at(child), 1) @ np.linalg.inv(D)
            axis = unit(a[:3])
            local[:, :3] += (local[:, :3] @ axis)[:, None] * axis * (np.linalg.norm(c[:3]) / np.linalg.norm(a[:3]) - 1)
        out += W[:, b, None] * (local @ D)[:, :3]
    mesh.P = out
    return mesh


def spread_twist(W, P, rig):
    """Hands each limb bone's weight to its twist bones according to the place along the limb."""
    W = W.copy()
    for limb, stops in TWIST:
        for side in "lr":
            bone = f"{limb}_{side}"
            a, b = rig.at(bone), rig.at(CHILD[bone])
            t = np.clip((P - a) @ (b - a) / ((b - a) @ (b - a)), 0, 1)
            share = W[:, rig.index[bone]].copy()
            W[:, rig.index[bone]] = 0
            at = np.array([s for _, s in stops])
            for k, (name, _) in enumerate(stops):
                hat = np.interp(t, at, np.eye(len(at))[k])
                W[:, rig.index[f"{name}_{side}"]] += share * hat
    return W


def strongest(W, count=8):
    """The largest weights of each point as (indices, weights), adding up to one."""
    i = np.argsort(-W, 1)[:, :count]
    w = np.take_along_axis(W, i, 1)
    w[w < 0.004] = 0
    return i, w / np.maximum(w.sum(1, keepdims=True), 1e-9)
