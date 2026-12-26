"""Position-based cloth: lets a garment settle on a body, and lays its panels flat for the texture."""
import numpy as np
from .mesh import nearest


def colour(pairs):
    """Splits constraints into groups that share no point, so each group can be solved at once."""
    used, groups = {}, []
    for k, (a, b) in enumerate(pairs.tolist()):
        ua, ub = used.setdefault(a, set()), used.setdefault(b, set())
        c = next(i for i in range(len(groups) + 1) if i not in ua and i not in ub)
        if c == len(groups):
            groups.append([])
        groups[c].append(k)
        ua.add(c)
        ub.add(c)
    return [np.array(g) for g in groups]


def bend_pairs(mesh):
    """The two points facing each other across every inner edge."""
    T = mesh.T
    e = np.concatenate([T[:, [0, 1]], T[:, [1, 2]], T[:, [2, 0]]])
    far = np.concatenate([T[:, 2], T[:, 0], T[:, 1]])
    key = np.minimum(e[:, 0], e[:, 1]) * len(mesh.P) + np.maximum(e[:, 0], e[:, 1])
    order = np.argsort(key, kind="stable")
    key, far = key[order], far[order]
    twin = np.nonzero(key[1:] == key[:-1])[0]
    return np.stack([far[twin], far[twin + 1]], 1)


def springs(pairs, rest, stiffness):
    length = np.linalg.norm(rest[pairs[:, 0]] - rest[pairs[:, 1]], axis=1)
    return [(pairs[g, 0], pairs[g, 1], length[g][:, None], 0.5 * stiffness) for g in colour(pairs)]


def pull(P, sets):
    """One pass that moves every pair of points towards its rest length."""
    for a, b, length, s in sets:
        d = P[b] - P[a]
        now = np.sqrt((d * d).sum(1, keepdims=True)) + 1e-9
        push = d * (s * (now - length) / now)
        P[a] += push
        P[b] -= push


def drape(mesh, rest, body, pinned, gap=0.45, steps=400, dt=1 / 240, bend=0.05, gravity=70.0, limit=None):
    """Lets the garment settle on the body. rest gives its unstretched shape; pinned (0..1) holds points at their start.

    Gravity is weak because one pass per step cannot hold a long chain of points against the real one; folds look the same.
    limit, if given, is a function that keeps points out of forbidden space."""
    P, start = mesh.P.copy(), mesh.P.copy()
    sets = springs(mesh.edges(), rest, 1.0) + springs(bend_pairs(mesh), rest, bend)
    normals, V = body.normals(), np.zeros_like(P)
    free = (1 - pinned)[:, None]
    for step in range(steps):
        if step % 12 == 0:
            near = nearest(P, body.P)[0][:, 0]
            at, away = body.P[near], normals[near]
        old = P.copy()
        V[:, 2] -= gravity * dt
        P = P + V * dt * free
        pull(P, sets)
        P = P * free + start * pinned[:, None]
        depth = gap - ((P - at) * away).sum(1)
        touch = depth > 0
        P[touch] += away[touch] * depth[touch, None]
        if limit:
            P = limit(P)
        V = (P - old) / dt * 0.985
        V[touch] *= 0.8  # friction
    mesh.P = P
    return mesh


def conformal(mesh, uv):
    """Unrolls each piece without folding it over (least-squares conformal map), turned and scaled to match the rough layout uv."""
    out, label = np.zeros((len(uv), 2)), mesh.parts()
    for k in np.unique(label):
        T = mesh.T[label[mesh.T[:, 0]] == k]
        used, t = np.unique(T, return_inverse=True)
        t = t.reshape(-1, 3)
        P, rough = mesh.P[used], uv[used] @ [1, 1j]
        a, b = P[t[:, 1]] - P[t[:, 0]], P[t[:, 2]] - P[t[:, 0]]
        length = np.linalg.norm(a, axis=1)
        x = (a * b).sum(1) / length
        y = np.sqrt(np.maximum((b * b).sum(1) - x * x, 1e-9))
        ra, rb = rough[t[:, 1]] - rough[t[:, 0]], rough[t[:, 2]] - rough[t[:, 0]]
        y = y * np.sign((ra.conj() * rb).imag.sum())  # the rough layout says which side is up
        corner = np.stack([0j * x, length + 0j, x + 1j * y], 1)
        w = (corner[:, [2, 0, 1]] - corner[:, [1, 2, 0]]) / np.sqrt(length * np.abs(y))[:, None]
        form = np.zeros((len(used), len(used)), complex)
        np.add.at(form, (t[:, :, None], t[:, None, :]), w.conj()[:, :, None] * w[:, None, :])
        pins = np.array([rough.real.argmin(), rough.real.argmax()])
        free = np.setdiff1d(np.arange(len(used)), pins)
        flat = rough.copy()
        flat[free] = np.linalg.solve(form[np.ix_(free, free)], -form[np.ix_(free, pins)] @ rough[pins])
        fit = np.linalg.lstsq(np.stack([flat, np.ones_like(flat)], 1), rough, rcond=None)[0]
        flat = flat * fit[0] + fit[1]
        out[used] = np.stack([flat.real, flat.imag], 1)
    return out


def flatten(mesh, uv, rounds=600):
    """Lays panels flat with as little stretch as possible, starting from a rough layout uv in cm."""
    uv = conformal(mesh, uv)
    sets = springs(mesh.edges(), mesh.P, 1.0)
    for _ in range(rounds):
        pull(uv, sets)
    return uv
