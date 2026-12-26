"""Builds the football kit as real cloth: cut from the body's surface, hung, draped and laid out in panels."""
import numpy as np
from .cloth import drape, flatten
from .layout import ATLAS, GLOVE_L, GLOVE_R, PLACE, SHIRT_BACK, SHIRT_FRONT, SHORTS_L, SHORTS_R, SLEEVE_L, SLEEVE_R, SOCK_L, SOCK_R
from .mesh import join, nearest, smoothstep, unit
from .simplify import simplify

ARM_PARTS = ("upperarm", "lowerarm", "hand", "index", "middle", "ring", "pinky", "thumb")


class Body:
    """The bare body on the game's skeleton, with coordinates along its limbs."""

    def __init__(self, mesh, rig):
        self.mesh, self.rig = mesh, rig
        self.arm_bones = [i for n, i in rig.index.items() if n.split("_")[0] in ARM_PARTS]

    def armness(self, mesh):
        return mesh.A["W"][:, self.arm_bones].sum(1)

    def along(self, P, bone, child):
        """Place along a limb, 0 at its joint and 1 at the next one, for each point's own side."""
        t = np.zeros(len(P))
        for side, mine in (("_l", P[:, 0] >= 0), ("_r", P[:, 0] < 0)):
            a, b = self.rig.at(bone + side), self.rig.at(child + side)
            t[mine] = (P[mine] - a) @ (b - a) / ((b - a) @ (b - a))
        return t

    def limb_line(self, bone, child):
        """The horizontal position of a left limb's axis as a function of height."""
        a, b = self.rig.at(bone + "_l"), self.rig.at(child + "_l")
        return lambda z: b[:2] + (a[:2] - b[:2]) * ((z - b[2]) / (a[2] - b[2]))[:, None]

    def arm_across(self, P):
        """Distance above and in front of the upper arm's axis."""
        up, ahead = np.zeros(len(P)), np.zeros(len(P))
        for side, mine in (("_l", P[:, 0] >= 0), ("_r", P[:, 0] < 0)):
            a, b = self.rig.at("upperarm" + side), self.rig.at("lowerarm" + side)
            axis = unit(b - a)
            for out, direction in ((up, (0, 0, 1.0)), (ahead, (0, 1.0, 0))):
                out[mine] = (P[mine] - a) @ unit(np.array(direction) - axis * (axis @ direction))
        return up, ahead + 1.0


class Tube:
    """Radius of a surface around an upright line, on a grid of height and angle, so cloth can hang from its widest part."""

    def __init__(self, P, centre, low, high, columns=72, blur=(2.0, 1.6)):
        self.centre, self.low, self.columns = centre, low, columns
        self.heights = np.arange(low, high, 1.0)
        a, r = self.polar(P)
        angles = np.arange(columns) * 2 * np.pi / columns - np.pi
        self.R = np.zeros((len(self.heights), columns))
        for i, z in enumerate(self.heights):
            da = (angles[:, None] - a + np.pi) % (2 * np.pi) - np.pi
            w = np.exp(-(da * 14 / blur[0]) ** 2 - ((z - P[:, 2]) / blur[1]) ** 2) + 1e-12
            self.R[i] = (w * r).sum(1) / w.sum(1)

    def polar(self, P):
        """Angle (0 in front, growing towards the player's left) and distance from the line."""
        d = P[:, :2] - self.centre(P[:, 2])
        return np.arctan2(d[:, 0], d[:, 1]), np.hypot(d[:, 0], d[:, 1])

    def hang(self, flare):
        """The surface cloth would take hanging from above, widening by flare per cm."""
        H = self.R.copy()
        for i in range(len(H) - 2, -1, -1):
            H[i] = np.maximum(H[i], H[i + 1] + flare)
        return H

    def look(self, grid, P):
        a, _ = self.polar(P)
        fa, fz = (a + np.pi) / (2 * np.pi) * self.columns, np.clip(P[:, 2] - self.low, 0, len(grid) - 1.001)
        i, j = fz.astype(int), np.floor(fa).astype(int)
        u, v = fz - i, fa - j
        row = lambda k: grid[k, j % self.columns] * (1 - v) + grid[k, (j + 1) % self.columns] * v
        return row(i) * (1 - u) + row(i + 1) * u

    def outward(self, P):
        a, _ = self.polar(P)
        return np.stack([np.sin(a), np.cos(a), 0 * a], 1)


def around(tube, grid, P, angle, start=0.0):
    """Distance along the surface from the direction start, for a first rough layout. angle is measured from start."""
    steps = np.linspace(0, np.pi, 40)
    out = np.zeros(len(P))
    for sign in (1, -1):
        mine = np.sign(angle) == sign
        Q, k = P[mine], np.arange(mine.sum())
        c = tube.centre(Q[:, 2])
        r = np.stack([tube.look(grid, np.c_[c + [np.sin(start + sign * s), np.cos(start + sign * s)], Q[:, 2]]) for s in steps])
        arc = np.concatenate([np.zeros((1, len(Q))), np.cumsum(np.hypot((r[1:] + r[:-1]) / 2 * steps[1], np.diff(r, axis=0)), 0)])
        f = np.abs(angle[mine]) / steps[1]
        i = np.minimum(f.astype(int), len(steps) - 2)
        out[mine] = sign * (arc[i, k] * (1 - f + i) + arc[i + 1, k] * (f - i))
    return out


def turned(angle, by):
    return (angle - by + np.pi) % (2 * np.pi) - np.pi


def per_point(mesh, values):
    """Hands a value per triangle to its points."""
    out = np.zeros(len(mesh.P), values.dtype)
    out[mesh.T.ravel()] = np.repeat(values, 3)
    return out


def split_panels(mesh, ahead, tube_panels, side_of):
    """Splits a garment into its panels, and opens tubes along the line where their angle jumps from pi to -pi.

    ahead marks triangles with positive angles. side_of gives each point's angle and its distance from the plane
    through that line. Returns the mesh and each point's angle with the right sign at the opening."""
    angle, off = side_of(mesh.P)
    opening = (np.abs(off) < 0.05) & (np.abs(angle) > 2)
    tube = np.isin(mesh.F["panel"], tube_panels)
    mesh.F["ahead"] = ahead
    mesh = mesh.split(mesh.F["panel"][:, None] * 2 + (opening[mesh.T] & (ahead & tube)[:, None]))
    ahead = per_point(mesh, mesh.F.pop("ahead"))
    angle, off = side_of(mesh.P)
    opening = (np.abs(off) < 0.05) & (np.abs(angle) > 2)
    return mesh, np.where(opening, np.where(ahead, np.pi, -np.pi), angle)


def placed(mesh):
    """Moves a garment's panels from their own cm to their place in the texture."""
    place = np.array([PLACE[k] for k in sorted(PLACE)])
    mesh.A["uv"] = (mesh.A["uv"] + place[per_point(mesh, mesh.F["panel"])]) / ATLAS
    return mesh


def neckline(P):
    """Height left below the neck opening, which dips at the front."""
    return 137.6 + (4.0 - P[:, 1]) * 0.45 - P[:, 2]


def shirt(body, long_sleeves):
    g = body.mesh.clip(body.mesh.P[:, 2] - 84.0)
    arm = body.armness(g) > 0.5
    end = 0.93 - body.along(g.P, "lowerarm", "hand") if long_sleeves else 0.74 - body.along(g.P, "upperarm", "lowerarm")
    g = g.clip(np.where(arm, end, 1.0))
    g = g.clip(np.where((g.P[:, 2] > 130) & (np.abs(g.P[:, 0]) < 14), neckline(g.P), 1.0)).largest_part()
    inner = 1.0 * ~g.boundary()
    g.smooth_border(6)
    g.P = g.smoothed(g.P, 12, 0.5, inner)
    g.A["W"] = g.smoothed(g.A["W"], 6)
    torso = 1 - smoothstep(0.25, 0.75, body.armness(g))
    tube = Tube(g.P[torso > 0.9], lambda z: np.stack([0 * z, 0 * z - 3.0], 1), 82.0, 127.0)
    drop = tube.look(tube.hang(-0.02), g.P) - tube.look(tube.R, g.P)
    g.P = g.P + tube.outward(g.P) * (0.92 * drop * torso * (1 - smoothstep(120, 127, g.P[:, 2])))[:, None] + g.normals() * 1.3
    g.P = g.smoothed(g.P, 4, 0.5, inner)
    g.smooth_border(4)
    return shirt_panels(g, body, tube)


def shirt_panels(g, body, tube):
    """Front, back and two sleeves. Each sleeve is one piece, closed under the arm."""
    armhole = lambda P: np.abs(P[:, 0]) - 17.2 + (P[:, 2] - 126) * 0.2
    g, sleeve = g.cut(armhole(g.P))
    g.F["sleeve"] = sleeve
    out = smoothstep(-5, 0, armhole(g.P))
    g, front = g.cut((g.P[:, 1] + 3.0 + 1.5 * smoothstep(118, 138, g.P[:, 2])) * (1 - out) + body.arm_across(g.P)[1] * out)
    sleeve, left = g.F.pop("sleeve"), g.P[g.T].mean(1)[:, 0] > 0
    g.F["panel"] = np.where(sleeve, np.where(left, SLEEVE_L, SLEEVE_R), np.where(front, SHIRT_FRONT, SHIRT_BACK))

    def side_of(P):
        up, ahead = body.arm_across(P)
        return np.arctan2(ahead, up), ahead
    g, angle = split_panels(g, front, (SLEEVE_L, SLEEVE_R), side_of)
    panel, uv = per_point(g, g.F["panel"]), np.zeros((len(g.P), 2))
    for k, start in ((SHIRT_FRONT, 0.0), (SHIRT_BACK, np.pi)):
        Q = g.P[panel == k]
        uv[panel == k] = np.stack([around(tube, tube.hang(-0.02), Q, turned(tube.polar(Q)[0], start), start), 146 - Q[:, 2]], 1)
    reach = body.along(g.P, "upperarm", "lowerarm") * np.linalg.norm(body.rig.at("lowerarm_l") - body.rig.at("upperarm_l"))
    for k, sign in ((SLEEVE_L, -1), (SLEEVE_R, 1)):
        uv[panel == k] = np.stack([sign * angle * 7.0, reach], 1)[panel == k]
    g.A["uv"] = flatten(g, uv)
    return g


def leg_panels(g, tube, grid, panels, start):
    """Makes the left and right halves of a leg garment one flat piece each, opened opposite the direction start."""
    g, left = g.cut(g.P[:, 0])
    g.F["panel"] = np.where(left, *panels)

    def side_of(P):
        a, r = tube.polar(np.abs(P) * [1, 0, 0] + P * [0, 1, 1])
        a = turned(a, start)
        return a, np.sin(a) * r
    g, ahead = g.cut(side_of(g.P)[1])
    g, angle = split_panels(g, ahead, panels, side_of)
    sign = np.where(per_point(g, g.F["panel"]) == panels[0], 1, -1)
    mirrored = np.c_[np.abs(g.P[:, 0]), g.P[:, 1:]]
    g.A["uv"] = flatten(g, np.stack([around(tube, grid, mirrored, angle, start) * sign, -g.P[:, 2]], 1))
    return g


def shorts(body):
    g = body.mesh.clip(body.mesh.P[:, 2] - 58.5)
    g = g.clip(97.0 - g.P[:, 2])
    g = g.keep((body.armness(g) < 0.5)[g.T].all(1)).largest_part()
    inner = 1.0 * ~g.boundary()
    g.smooth_border(6)
    g.P = g.smoothed(g.P, 16, 0.5, inner)
    g.A["W"] = g.smoothed(g.A["W"], 8)
    mirrored = np.c_[np.abs(g.P[:, 0]), g.P[:, 1:]]
    tube = Tube(mirrored, body.limb_line("thigh", "calf"), 56.0, 99.0)
    H = tube.hang(0.05)
    low = 1 - smoothstep(80, 92, g.P[:, 2])
    side = np.where(g.P[:, 0] >= 0, 1.0, -1.0)[:, None]
    out = tube.outward(mirrored) * np.c_[side, np.ones_like(side), side]
    g.P = g.P + out * (0.8 * (tube.look(H, mirrored) - tube.look(tube.R, mirrored)) * low)[:, None] + g.normals() * (0.5 + 0.9 * low)[:, None]
    below = g.P[:, 2] < 78
    g.P[below, 0] = np.where(side[below, 0] * g.P[below, 0] < 0.5, 0.5 * side[below, 0], g.P[below, 0])
    g.P = g.smoothed(g.P, 4, 0.5, inner)
    g.smooth_border(4)
    return leg_panels(g, tube, H, (SHORTS_L, SHORTS_R), np.pi / 2)


def socks(body):
    g = body.mesh.clip(body.mesh.P[:, 2] - 8.0)
    g = g.clip(46.5 - g.P[:, 2])
    g.P = g.smoothed(g.P, 2, 0.5, 1.0 * ~g.boundary())
    g.smooth_border(4)
    g.A["W"] = g.smoothed(g.A["W"], 3)
    turnover = smoothstep(41.6, 42.0, g.P[:, 2]) * (1 - smoothstep(46.0, 46.8, g.P[:, 2]))
    shin = np.exp(-((g.P[:, 2] - 29) / 9) ** 4) * smoothstep(0.2, 0.9, g.normals()[:, 1])
    g.P = g.P + g.normals() * (0.5 + 0.35 * turnover + 0.5 * shin)[:, None]
    mirrored = np.c_[np.abs(g.P[:, 0]), g.P[:, 1:]]
    tube = Tube(mirrored, body.limb_line("calf", "foot"), 7.0, 48.0)
    return leg_panels(g, tube, tube.R, (SOCK_L, SOCK_R), 0.0)


def gloves(body):
    """A keeper's gloves: padded fingers and a cuff that goes under the sleeve. Palms lie next to the backs in the texture."""
    hands = body.mesh.keep((body.armness(body.mesh) > 0.5)[body.mesh.T].all(1))
    hands = hands.clip(body.along(hands.P, "lowerarm", "hand") - 0.78)
    out = []
    for side, panel, mine in (("_l", GLOVE_L, hands.P[:, 0] > 0), ("_r", GLOVE_R, hands.P[:, 0] < 0)):
        g = hands.keep(mine[hands.T].all(1)).largest_part()
        wrist, knuckle = body.rig.at("hand" + side), body.rig.at("middle_01" + side)
        ahead = unit(knuckle - wrist)
        across = body.rig.at("index_01" + side) - body.rig.at("pinky_01" + side)
        across = unit(across - ahead * (across @ ahead))
        back = np.cross(ahead, across) * (1 if side == "_l" else -1)
        g.P = g.smoothed(g.P, 2)
        g.P += g.normals() * (0.12 + 0.30 * smoothstep(-3.5, -0.5, (g.P - wrist) @ ahead) + 0.12 * smoothstep(0, 9, (g.P - wrist) @ ahead))[:, None]
        g = simplify(g, 700)
        g, outer = g.cut(unit(g.smoothed(g.normals(), 3)) @ back, 0.08)
        g = g.split(np.repeat(outer[:, None], 3, 1))
        d = g.P - wrist
        g.A["uv"] = np.stack([(d @ across) * np.where(per_point(g, outer), 1, -1) * 0.95 + np.where(per_point(g, outer), -6.0, 6.0), d @ ahead], 1)
        g.F["panel"] = np.full(len(g.T), panel)
        out.append(g)
    return join(out)


def settle(garment, body, pinned, ease, passes=((500, 70.0, 0.05), (260, 20.0, 0.03))):
    """Drapes a garment, twice as fine in each pass. ease gives, per point, how much larger the cloth is cut than it hangs.

    Returns the garment from coarse to fine. A coarser one's points are the first points of a finer one."""
    garment.A["rest"] = garment.P * ease(garment.P)
    stages = [garment]
    for steps, gravity, bend in passes:
        garment = garment.subdivide()
        joined, index = garment.weld()
        joined.P = joined.smoothed(joined.P, 2, 0.5, 1.0 * ~joined.boundary())
        drape(joined, joined.A["rest"], body, pinned(joined.P), steps=steps, gravity=gravity, bend=bend)
        garment.P = joined.P[index]
        stages.append(garment)
    return stages


def refined(garment, rounds=2):
    """A tight garment from coarse to fine, without draping."""
    stages = [garment]
    for _ in range(rounds):
        garment = garment.subdivide()
        joined, index = garment.weld()
        joined.P = joined.smoothed(joined.P, 1, 0.5, 1.0 * ~joined.boundary())
        garment.P = joined.P[index]
        stages.append(garment)
    return stages


def marked(stages):
    """Gives all stages the finest shape, and adds what the kit texture needs to know to the finest: distance from the
    open edges, the collar and the panel seams, and the depth in a fold. Boots carry a mask of their sole."""
    finest = stages[-1]
    joined, index = finest.weld()
    edge = joined.boundary()
    collar = edge & (joined.P[:, 2] > 128) & (np.abs(joined.P[:, 0]) < 13)
    copies = np.bincount(index, minlength=len(joined.P)) > 1
    reach = lambda chosen: nearest(joined.P, joined.P[chosen])[1][:, 0] if chosen.any() else np.full(len(joined.P), 99.0)
    depth = ((joined.smoothed(joined.P, 14) - joined.P) * joined.normals()).sum(1)
    finest.A["marks"] = np.stack([reach(edge & ~collar), reach(collar), reach(copies & ~edge), depth], 1)[index]
    finest.A.setdefault("sole", np.zeros((len(finest.P), 1)))
    if "stud" not in finest.F:
        for stage in stages[:-1]:
            stage.P = finest.P[:len(stage.P)].copy()
    return stages
