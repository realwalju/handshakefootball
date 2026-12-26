"""A small triangle-mesh toolkit on numpy arrays, used by the scripts that build the footballers."""
import numpy as np


def cross(a, b):
    return np.stack([a[..., 1] * b[..., 2] - a[..., 2] * b[..., 1],
                     a[..., 2] * b[..., 0] - a[..., 0] * b[..., 2],
                     a[..., 0] * b[..., 1] - a[..., 1] * b[..., 0]], -1)


def unit(v):
    return v / np.maximum(np.linalg.norm(v, axis=-1, keepdims=True), 1e-9)


def smoothstep(low, high, x):
    t = np.clip((x - low) / (high - low), 0.0, 1.0)
    return t * t * (3 - 2 * t)


class Mesh:
    """Points P (n,3) and triangles T (m,3), with attributes per point in A, each (n,k), and per triangle in F, each (m,)."""

    def __init__(self, P, T, A=None, F=None):
        self.P, self.T = np.asarray(P, np.float64), np.asarray(T, np.int64)
        self.A, self.F = dict(A or {}), dict(F or {})

    def copy(self):
        return Mesh(self.P.copy(), self.T.copy(), {k: v.copy() for k, v in self.A.items()}, {k: v.copy() for k, v in self.F.items()})

    def normals(self):
        a, b, c = (self.P[self.T[:, i]] for i in range(3))
        face = cross(c - a, b - a)  # Unreal's winding
        return unit(np.stack([sum(np.bincount(self.T[:, i], face[:, k], len(self.P)) for i in range(3)) for k in range(3)], 1))

    def edges(self):
        e = np.sort(np.concatenate([self.T[:, [0, 1]], self.T[:, [1, 2]], self.T[:, [2, 0]]]), 1)
        return np.unique(e, axis=0)

    def boundary_edges(self):
        e = np.concatenate([self.T[:, [0, 1]], self.T[:, [1, 2]], self.T[:, [2, 0]]])
        _, first, count = np.unique(np.sort(e, 1), axis=0, return_index=True, return_counts=True)
        return e[first[count == 1]]

    def boundary(self):
        mask = np.zeros(len(self.P), bool)
        mask[self.boundary_edges()] = True
        return mask

    def keep(self, triangles):
        """The part made of the given triangles, without unused points."""
        used, inverse = np.unique(self.T[triangles], return_inverse=True)
        return Mesh(self.P[used], inverse.reshape(-1, 3), {k: v[used] for k, v in self.A.items()}, {k: v[triangles] for k, v in self.F.items()})

    def weld(self, tolerance=2e-3):
        """Joins points in the same place. Returns the new mesh and, for each old point, its new index."""
        _, first, inverse = np.unique(np.round(self.P / tolerance).astype(np.int64), axis=0, return_index=True, return_inverse=True)
        inverse = inverse.ravel()
        T = inverse[self.T]
        ok = (T[:, 0] != T[:, 1]) & (T[:, 1] != T[:, 2]) & (T[:, 2] != T[:, 0])
        return Mesh(self.P[first], T[ok], {k: v[first] for k, v in self.A.items()}, {k: v[ok] for k, v in self.F.items()}), inverse

    def blend(self, corners, weights):
        """New points as weighted mixes of old ones, attributes included."""
        mix = lambda v: (v[corners] * weights[..., None]).sum(1)
        return mix(self.P), {k: mix(v) for k, v in self.A.items()}

    def with_edge_points(self, edges, weights):
        """Adds one point on each edge. Returns the new mesh and a function that finds the point on edge (a, b)."""
        P, A = self.blend(edges, weights)
        size = len(self.P)
        keys = edges[:, 0] * size + edges[:, 1]

        def at(a, b):
            return size + np.searchsorted(keys, np.minimum(a, b) * size + np.maximum(a, b))
        return Mesh(np.concatenate([self.P, P]), self.T, {k: np.concatenate([v, A[k]]) for k, v in self.A.items()}, self.F), at

    def cut(self, field, snap=0.35):
        """Cuts triangles along the line where field (one value per point) is zero.

        Returns the new mesh and a mask of the triangles on the positive side. Points closer to the line than
        that fraction of an edge are moved onto it, which avoids slivers."""
        mesh, field = self._snapped(np.array(field, float), snap)
        inside = field >= 0
        count = inside[mesh.T].sum(1)
        mixed = mesh.T[(count == 1) | (count == 2)]
        e = np.sort(np.concatenate([mixed[:, [0, 1]], mixed[:, [1, 2]], mixed[:, [2, 0]]]), 1)
        e = np.unique(e[inside[e[:, 0]] != inside[e[:, 1]]], axis=0)
        t = field[e[:, 0]] / (field[e[:, 0]] - field[e[:, 1]])
        grown, at = mesh.with_edge_points(e, np.stack([1 - t, t], 1))
        whole = (count == 0) | (count == 3)
        T, side, origin = [mesh.T[whole]], [count[whole] == 3], [np.nonzero(whole)[0]]
        for wanted in (1, 2):
            rows = np.nonzero(count == wanted)[0]
            tri = mesh.T[rows]
            odd = np.argmax(inside[tri] == (wanted == 1), 1)  # the corner that is alone on its side
            r = np.arange(len(tri))
            a, b, c = tri[r, odd], tri[r, (odd + 1) % 3], tri[r, (odd + 2) % 3]
            T += [np.stack([a, at(a, b), at(a, c)], 1), np.stack([at(a, b), b, c], 1), np.stack([at(a, b), c, at(a, c)], 1)]
            side += [np.full(len(tri), wanted == 1), np.full(2 * len(tri), wanted == 2)]
            origin += [rows, rows, rows]
        origin = np.concatenate(origin)
        out = Mesh(grown.P, np.concatenate(T), grown.A, {**{k: v[origin] for k, v in mesh.F.items()}, "side": np.concatenate(side)})
        out = out.weld(1e-4)[0].keep(slice(None))
        return out, out.F.pop("side")

    def clip(self, field, snap=0.35):
        """The part where field is above zero, with a clean border."""
        mesh, side = self.cut(field, snap)
        return mesh.keep(side)

    def _snapped(self, field, snap):
        e = self.edges()
        e = e[(field[e[:, 0]] >= 0) != (field[e[:, 1]] >= 0)]
        e = np.concatenate([e, e[:, ::-1]])
        t = field[e[:, 0]] / (field[e[:, 0]] - field[e[:, 1]])
        order = np.argsort(-t)
        e, t = e[order], t[order]
        near = t < snap
        P, A = self.blend(e[near], np.stack([1 - t[near], t[near]], 1))
        out, v = self.copy(), e[near, 0]
        out.P[v] = P
        for k in A:
            out.A[k][v] = A[k]
        field[v] = 0
        return out, field

    def subdivide(self):
        """Splits every triangle in four. The old points keep their numbers."""
        e = self.edges()
        out, at = self.with_edge_points(e, np.full((len(e), 2), 0.5))
        a, b, c = self.T.T
        ab, bc, ca = at(a, b), at(b, c), at(c, a)
        out.T = np.concatenate([np.stack(t, 1) for t in ((a, ab, ca), (ab, b, bc), (ca, bc, c), (ab, bc, ca))])
        out.F = {k: np.tile(v, 4) for k, v in self.F.items()}
        return out

    def split(self, label):
        """Gives points their own copy for each label (m,3) that the triangle corners using them carry."""
        key = self.T.ravel() * (int(label.max()) + 1) + label.ravel()
        _, first, inverse = np.unique(key, return_index=True, return_inverse=True)
        old = self.T.ravel()[first]
        return Mesh(self.P[old], inverse.reshape(-1, 3), {k: v[old] for k, v in self.A.items()}, self.F)

    def smoothed(self, values, rounds, strength=0.5, mask=None):
        """Averages values over neighbouring points. mask (n,) scales the effect per point."""
        e = self.edges()
        i, j = np.concatenate([e[:, 0], e[:, 1]]), np.concatenate([e[:, 1], e[:, 0]])
        order = np.argsort(i, kind="stable")
        i, j = i[order], j[order]
        start = np.searchsorted(i, np.arange(len(self.P)))
        degree = np.maximum(np.bincount(i, minlength=len(self.P)), 1)[:, None]
        values = np.array(values, np.float64)
        flat = values.reshape(len(values), -1)
        s = strength if mask is None else strength * np.asarray(mask)[:, None]
        for _ in range(rounds):
            flat += s * (np.add.reduceat(flat[j], start, axis=0) / degree - flat)
        return flat.reshape(values.shape)

    def smooth_border(self, rounds, strength=0.5):
        """Evens out open borders along their own length."""
        e = self.boundary_edges()
        ring = np.bincount(e.ravel(), minlength=len(self.P)) == 2
        for _ in range(rounds):
            total = np.stack([np.bincount(e[:, 0], self.P[e[:, 1], k], len(self.P)) + np.bincount(e[:, 1], self.P[e[:, 0], k], len(self.P)) for k in range(3)], 1)
            self.P[ring] += strength * (total[ring] / 2 - self.P[ring])
        return self

    def parts(self):
        """A label per point, equal for connected points."""
        label = np.arange(len(self.P))
        e = self.edges()
        while True:
            low = np.minimum(label[e[:, 0]], label[e[:, 1]])
            new = label.copy()
            np.minimum.at(new, e[:, 0], low)
            np.minimum.at(new, e[:, 1], low)
            new = new[new]
            if np.array_equal(new, label):
                return label
            label = new

    def largest_part(self):
        label = self.parts()
        return self.keep((label == np.bincount(label).argmax())[self.T].all(1))


def join(meshes):
    """One mesh from several with the same attributes."""
    offsets = np.cumsum([0] + [len(m.P) for m in meshes[:-1]])
    return Mesh(np.concatenate([m.P for m in meshes]), np.concatenate([m.T + o for m, o in zip(meshes, offsets)]),
                {k: np.concatenate([m.A[k] for m in meshes]) for k in meshes[0].A}, {k: np.concatenate([m.F[k] for m in meshes]) for k in meshes[0].F})


def nearest(points, targets, k=1, chunk=4000):
    """Indices and distances of the k targets closest to each point."""
    A, B = np.asarray(points, np.float32), np.asarray(targets, np.float32)
    centre = B.mean(0)
    A, B = A - centre, B - centre
    bb = (B * B).sum(1)
    index, distance = [], []
    for s in range(0, len(A), chunk):
        a = A[s:s + chunk]
        d = (a * a).sum(1)[:, None] + bb - 2 * (a @ B.T)
        i = np.argmin(d, 1)[:, None] if k == 1 else np.argpartition(d, k, axis=1)[:, :k]
        index.append(i)
        distance.append(np.sqrt(np.maximum(np.take_along_axis(d, i, 1), 0)))
    return np.concatenate(index), np.concatenate(distance)


def barycentric(p, a, b, c):
    """Barycentric weights of the point of triangle abc closest to p."""
    ab, ac, ap = b - a, c - a, p - a
    d00, d01, d11 = (ab * ab).sum(1), (ab * ac).sum(1), (ac * ac).sum(1)
    d20, d21 = (ap * ab).sum(1), (ap * ac).sum(1)
    det = np.maximum(d00 * d11 - d01 * d01, 1e-12)
    v, w = (d11 * d20 - d01 * d21) / det, (d00 * d21 - d01 * d20) / det
    result = np.stack([1 - v - w, v, w], 1)
    out = result.min(1) < 0
    if out.any():
        corner = np.stack([a[out], b[out], c[out]], 1)
        q, best, edge = p[out], np.full(out.sum(), np.inf), np.zeros((out.sum(), 3))
        for i, j in ((0, 1), (1, 2), (2, 0)):
            e = corner[:, j] - corner[:, i]
            t = np.clip(((q - corner[:, i]) * e).sum(1) / np.maximum((e * e).sum(1), 1e-12), 0, 1)
            d = np.linalg.norm(corner[:, i] + e * t[:, None] - q, axis=1)
            win = d < best
            best[win] = d[win]
            edge[win] = 0
            edge[win, i], edge[win, j] = 1 - t[win], t[win]
        result[out] = edge
    return result


def closest_on_surface(points, P, T, tries=6):
    """Closest point of a surface to each point (2D or 3D), as corners and weights for Mesh.blend, and its distance."""
    near, _ = nearest(points, P, tries)
    order = np.argsort(T.ravel(), kind="stable")
    owner = np.repeat(np.arange(len(T)), 3)[order]
    start = np.searchsorted(T.ravel()[order], np.arange(len(P) + 1))
    best = np.full(len(points), np.inf)
    corners, weights = np.zeros((len(points), 3), np.int64), np.zeros((len(points), 3))
    for t in range(tries):
        for slot in range(int((start[1:] - start[:-1]).max())):
            at = start[near[:, t]] + slot
            ok = np.nonzero(at < start[near[:, t] + 1])[0]
            if not len(ok):
                break
            tri = T[owner[at[ok]]]
            w = barycentric(points[ok], *(P[tri[:, i]] for i in range(3)))
            d = np.linalg.norm((P[tri] * w[..., None]).sum(1) - points[ok], axis=1)
            win = d < best[ok]
            best[ok[win]], corners[ok[win]], weights[ok[win]] = d[win], tri[win], w[win]
    return corners, weights, best
