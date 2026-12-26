"""Makes meshes cheaper by pulling points into their neighbours, the least visible ones first."""
import heapq
import numpy as np
from .mesh import Mesh


def simplify(mesh, count, rim=6.0):
    """The mesh with about count triangles. Only original points remain, so attributes stay exact. rim protects open edges."""
    P = mesh.P.tolist()
    _, joined = mesh.weld()
    place = joined.tolist()  # points split by a texture seam share a place
    spot = {}
    for i, k in enumerate(place):
        spot.setdefault(k, P[i])
    faces = {i: t for i, t in enumerate(mesh.T.tolist()) if len({place[c] for c in t}) == 3}
    around = {k: set() for k in spot}
    for i, t in faces.items():
        for c in t:
            around[place[c]].add(i)

    def normal(a, b, c):
        x1, y1, z1, x2, y2, z2 = b[0] - a[0], b[1] - a[1], b[2] - a[2], c[0] - a[0], c[1] - a[1], c[2] - a[2]
        return y1 * z2 - z1 * y2, z1 * x2 - x1 * z2, x1 * y2 - y1 * x2

    def plane(n, p, weight):
        """The squared distance to a plane as the ten numbers of a quadratic form."""
        size = (n[0] * n[0] + n[1] * n[1] + n[2] * n[2]) ** 0.5
        if size < 1e-12:
            return [0.0] * 10
        a, b, c = n[0] / size, n[1] / size, n[2] / size
        d = -(a * p[0] + b * p[1] + c * p[2])
        return [weight * v for v in (a * a, a * b, a * c, a * d, b * b, b * c, b * d, c * c, c * d, d * d)]

    form = {k: [0.0] * 10 for k in spot}
    rims = {}
    for t in faces.values():
        a, b, c = (spot[place[i]] for i in t)
        n = normal(a, b, c)
        q = plane(n, a, 0.5 * (n[0] ** 2 + n[1] ** 2 + n[2] ** 2) ** 0.5)
        for i in range(3):
            u, v = place[t[i]], place[t[(i + 1) % 3]]
            form[u] = [x + y for x, y in zip(form[u], q)]
            key = (min(u, v), max(u, v))
            rims[key] = None if key in rims else n
    open_edges = {k for k, n in rims.items() if n}
    on_rim = {i for k in open_edges for i in k}
    for u, v in open_edges:
        a, b, n = spot[u], spot[v], rims[(u, v)]
        e = [b[i] - a[i] for i in range(3)]
        wall = (e[1] * n[2] - e[2] * n[1], e[2] * n[0] - e[0] * n[2], e[0] * n[1] - e[1] * n[0])
        q = plane(wall, a, rim * (e[0] ** 2 + e[1] ** 2 + e[2] ** 2))
        for k in (u, v):
            form[k] = [x + y for x, y in zip(form[k], q)]

    stamp = dict.fromkeys(spot, 0)
    heap = []

    def offer(u, v):
        if u in on_rim and v not in on_rim:
            return
        q, (x, y, z), a = form[u], spot[v], spot[u]
        error = (q[0] * x * x + 2 * q[1] * x * y + 2 * q[2] * x * z + 2 * q[3] * x + q[4] * y * y + 2 * q[5] * y * z + 2 * q[6] * y + q[7] * z * z + 2 * q[8] * z + q[9])
        apart = (x - a[0]) ** 2 + (y - a[1]) ** 2 + (z - a[2]) ** 2
        heapq.heappush(heap, (error + 1e-3 * apart * apart, u, v, stamp[u], stamp[v]))

    def beside(k):
        return {place[c] for f in around[k] for c in faces[f]} - {k}

    for u in spot:
        for v in beside(u):
            offer(u, v)
    while len(faces) > count and heap:
        _, u, v, su, sv = heapq.heappop(heap)
        if u not in around or v not in around or stamp[u] != su or stamp[v] != sv:
            continue
        shared = around[u] & around[v]
        if len(beside(u) & beside(v)) != len(shared):
            continue
        if u in on_rim and len(shared) != 1:
            continue
        corner = {}
        for f in shared:
            t = faces[f]
            corner[next(c for c in t if place[c] == u)] = next(c for c in t if place[c] == v)
        moved, good = {}, True
        for f in around[u] - shared:
            t = faces[f]
            i = next(k for k in range(3) if place[t[k]] == u)
            if t[i] not in corner:  # would drag the texture across a seam
                good = False
                break
            new = list(t)
            new[i] = corner[t[i]]
            n0, n1 = normal(*(spot[place[c]] for c in t)), normal(*(spot[place[c]] for c in new))
            dot = n0[0] * n1[0] + n0[1] * n1[1] + n0[2] * n1[2]
            if dot < 0.35 * ((n0[0] ** 2 + n0[1] ** 2 + n0[2] ** 2) * (n1[0] ** 2 + n1[1] ** 2 + n1[2] ** 2)) ** 0.5:
                good = False
                break
            moved[f] = new
        if not good:
            continue
        for f in shared:
            for c in faces.pop(f):
                around[place[c]].discard(f)
        for f, t in moved.items():
            faces[f] = t
            around[v].add(f)
        del around[u]
        form[v] = [x + y for x, y in zip(form[v], form[u])]
        near = beside(v)
        stamp[v] += 1
        for w in near:
            offer(v, w)
            offer(w, v)
    chosen = sorted(faces)
    used, T = np.unique(np.array([faces[f] for f in chosen]), return_inverse=True)
    return Mesh(mesh.P[used], T.reshape(-1, 3), {k: v[used] for k, v in mesh.A.items()}, {k: v[chosen] for k, v in mesh.F.items()})
