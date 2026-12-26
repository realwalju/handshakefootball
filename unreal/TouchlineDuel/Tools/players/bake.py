"""Draws meshes into texture space and turns shape into normal maps."""
import numpy as np
from .mesh import cross, unit


def cover(uv, T, size):
    """Which triangle covers each pixel of a square texture, and where in it. uv runs from 0 to 1."""
    owner, where = np.full(size * size, -1, np.int64), np.zeros((size * size, 3), np.float32)
    A, B, C = (uv[T[:, i]] * size for i in range(3))
    low, high = np.floor(np.minimum(np.minimum(A, B), C)).astype(int), np.ceil(np.maximum(np.maximum(A, B), C)).astype(int)
    det = (B[:, 0] - A[:, 0]) * (C[:, 1] - A[:, 1]) - (C[:, 0] - A[:, 0]) * (B[:, 1] - A[:, 1])
    extent = np.maximum(high - low, 1).max(1)
    usable = np.nonzero(np.abs(det) > 1e-9)[0]
    s = 2
    while s <= size:
        mine = usable[(extent[usable] <= s) & (extent[usable] > (s // 2 if s > 2 else 0))]
        x, y = np.meshgrid(np.arange(s + 1), np.arange(s + 1))
        grid = np.stack([x.ravel(), y.ravel()], 1)
        step = max(1, int(3e6 // len(grid)))
        for start in range(0, len(mine), step):
            t = mine[start:start + step]
            pixel = low[t][:, None] + grid[None]
            q = pixel + 0.5
            a, b, c, d = A[t][:, None], B[t][:, None], C[t][:, None], det[t][:, None]
            w1 = ((q[..., 0] - a[..., 0]) * (c[..., 1] - a[..., 1]) - (c[..., 0] - a[..., 0]) * (q[..., 1] - a[..., 1])) / d
            w2 = ((b[..., 0] - a[..., 0]) * (q[..., 1] - a[..., 1]) - (q[..., 0] - a[..., 0]) * (b[..., 1] - a[..., 1])) / d
            w0 = 1 - w1 - w2
            hit = (np.minimum(np.minimum(w0, w1), w2) >= -1e-4) & (pixel >= 0).all(2) & (pixel < size).all(2)
            i, j = np.nonzero(hit)
            k = pixel[i, j, 1] * size + pixel[i, j, 0]
            owner[k] = t[i]
            where[k] = np.stack([w0[i, j], w1[i, j], w2[i, j]], 1)
        s *= 2
    return owner.reshape(size, size), where.reshape(size, size, 3)


def fill(image, covered, rounds=12):
    """Spreads the image into the empty space around the panels, so seams do not show when it is scaled down."""
    image, covered = image.copy(), covered.copy()
    for _ in range(rounds):
        total, count = np.zeros_like(image), np.zeros(covered.shape)
        for shift, axis in ((1, 0), (-1, 0), (1, 1), (-1, 1)):
            near = np.roll(covered, shift, axis)
            total += np.roll(image, shift, axis) * near[..., None]
            count += near
        new = ~covered & (count > 0)
        image[new] = total[new] / count[new][:, None]
        covered |= new
    return image


def tangents(mesh):
    """Directions of growing u and v at each point, as the engine uses them for normal maps."""
    P, uv, T = mesh.P, mesh.A["uv"], mesh.T
    e1, e2 = P[T[:, 1]] - P[T[:, 0]], P[T[:, 2]] - P[T[:, 0]]
    d1, d2 = uv[T[:, 1]] - uv[T[:, 0]], uv[T[:, 2]] - uv[T[:, 0]]
    det = d1[:, 0] * d2[:, 1] - d1[:, 1] * d2[:, 0]
    det = np.where(np.abs(det) < 1e-12, 1e-12, det)[:, None]
    along = (e1 * d2[:, 1:] - e2 * d1[:, 1:]) / det
    down = (e2 * d1[:, :1] - e1 * d2[:, :1]) / det
    gather = lambda v: unit(np.stack([sum(np.bincount(T[:, i], unit(v)[:, k], len(P)) for i in range(3)) for k in range(3)], 1))
    return gather(along), gather(down)


def folds(coarse, coarse_normals, fine, fine_normals, size):
    """The fine mesh's normals as seen from the coarse one, on the texture both share. Returns the image and its cover."""
    owner, where = cover(fine.A["uv"], fine.T, size)
    covered = owner >= 0
    mix = lambda values, tri: unit((values[tri] * where[covered][..., None]).sum(1))
    wanted = mix(fine_normals, fine.T[owner[covered]])
    owner, where = cover(coarse.A["uv"], coarse.T, size)
    both = covered & (owner >= 0)
    wanted = wanted[both[covered]]
    tri, w = coarse.T[owner[both]], where[both][..., None]
    along, down = tangents(coarse)
    N = unit((coarse_normals[tri] * w).sum(1))
    X = (along[tri] * w).sum(1)
    X = unit(X - N * (X * N).sum(1)[:, None])
    Y = cross(N, X)
    Y *= np.sign((Y * (down[tri] * w).sum(1)).sum(1))[:, None]
    image = np.zeros((size, size, 3))
    image[..., 2] = 1
    image[both] = np.stack([(wanted * X).sum(1), (wanted * Y).sum(1), np.maximum((wanted * N).sum(1), 0.2)], 1)
    return image, both


def relief(height, strength):
    """Tangent-space normals of a height image (in pixels), wrapping at the edges."""
    dx = (np.roll(height, -1, 1) - np.roll(height, 1, 1)) * 0.5 * strength
    dy = (np.roll(height, -1, 0) - np.roll(height, 1, 0)) * 0.5 * strength
    return unit(np.stack([-dx, -dy, np.ones_like(dx)], -1))


def layered(base, detail):
    """Adds the detail of one normal map to another."""
    return unit(np.stack([base[..., 0] + detail[..., 0], base[..., 1] + detail[..., 1], base[..., 2] * detail[..., 2]], -1))


def blurred(image, radius):
    """A soft average, wrapping at the edges."""
    for _ in range(3):
        for axis in (0, 1):
            total = np.cumsum(np.concatenate([np.take(image, range(-radius - 1, 0), axis), image, np.take(image, range(radius), axis)], axis), axis)
            n = image.shape[axis]
            image = (np.take(total, range(2 * radius + 1, n + 2 * radius + 1), axis) - np.take(total, range(0, n), axis)) / (2 * radius + 1)
    return image


def distance(mask):
    """Distance in pixels to the nearest set pixel, exact."""
    n = max(mask.shape)
    steps = np.arange(n, dtype=np.float32)
    square = (steps[:, None] - steps) ** 2
    field = np.where(mask, 0, 1e6).astype(np.float32)
    for _ in range(2):  # nearest along the columns, then along the rows
        h, w = field.shape
        field = np.stack([(field + square[y, :h, None]).min(0) for y in range(h)]).T
    return np.sqrt(field)
