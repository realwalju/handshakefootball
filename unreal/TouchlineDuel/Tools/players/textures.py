"""Paints the footballers' textures that need no source material: letters, crests, cloth and kit detail."""
import os
import numpy as np
from PIL import Image, ImageDraw, ImageFont
from . import layout, store
from .bake import blurred, cover, distance, fill, folds, layered, relief
from .mesh import smoothstep

ENGINE_FONTS = os.path.join("Content", "Slate", "Fonts")


def save(name, image):
    """Writes values from 0 to 1 as a PNG."""
    Image.fromarray((np.clip(image, 0, 1) * 255 + 0.5).astype(np.uint8)).save(os.path.join(store.folder, name + ".png"))


def load(name, size=None):
    """A source texture as values from 0 to 1, if wanted at another size."""
    image = Image.open(os.path.join(store.folder, name + ".png")).convert("RGB")
    return np.asarray(image.resize((size, size), Image.LANCZOS) if size else image) / 255.0


def encoded(normals):
    return normals * 0.5 + 0.5


def field(mask, spread):
    """A distance field: 0.5 on the edge, 1 inside, 0 outside, reaching spread pixels either way."""
    return np.clip(0.5 + (distance(~mask) - distance(mask)) / (2 * spread), 0, 1)


def glyph(font, letter, size, tall=0.72):
    """One letter, stretched so that all have the same height and nearly the same width, as on real shirts."""
    big = Image.new("L", (1200, 1200))
    ImageDraw.Draw(big).text((200, 100), letter, font=font, fill=255)
    cut = big.crop(big.getbbox())
    share = layout.WIDE.get(letter, layout.NARROW.get(letter, 1.0))
    w, h = int(size * tall * 0.62 * share), int(size * tall)
    out = Image.new("L", (size, size))
    out.paste(cut.resize((w, h), Image.LANCZOS), ((size - w) // 2, (size - h) // 2))
    return np.asarray(out) > 127


def crest_shapes(size):
    """Two invented crests, each as an outline and an emblem: a shield with a coral branch, a disc with a rising bird."""
    y, x = (np.mgrid[:size, :size] + 0.5) / size * 2 - 1
    shield = (np.abs(x) < 0.62) & (y > -0.72) & (y < 0.76) & (np.abs(x) < 0.62 * np.sqrt(np.clip(1 - np.clip((y - 0.05) / 0.72, 0, 1) ** 2, 0, 1)))
    branch = Image.new("L", (size, size))
    pen, at = ImageDraw.Draw(branch), lambda a, b: ((a + 1) / 2 * size, (b + 1) / 2 * size)
    for a, b, width in (((0, 0.55), (0, -0.05), 9), ((0, 0.2), (-0.3, -0.15), 7), ((-0.3, -0.15), (-0.3, -0.45), 6), ((0, 0.05), (0.28, -0.25), 7),
                        ((0.28, -0.25), (0.3, -0.52), 6), ((0, -0.05), (-0.06, -0.55), 7), ((-0.17, 0), (-0.42, -0.02), 5), ((0.16, -0.12), (0.42, -0.06), 5)):
        pen.line([at(*a), at(*b)], fill=255, width=max(2, int(width * size / 128)))
        for p in (a, b):
            r = width / 128
            pen.ellipse([at(p[0] - r, p[1] - r), at(p[0] + r, p[1] + r)], fill=255)
    disc = np.hypot(x, y) < 0.74
    wing = np.abs(y - (0.12 - 0.55 * np.abs(x) ** 0.8 + 0.25 * np.abs(x) ** 2 * 1.6)) < 0.11 * (1 - np.abs(x) / 0.66)
    body = np.hypot(x / 0.1, (y - 0.12) / 0.3) < 1
    waves = (np.abs(((y - 0.42) * 6 + 0.35 * np.sin(x * 9)) % 1 - 0.5) < 0.2) & (y > 0.4) & (np.hypot(x, y) < 0.64)
    return {layout.CREST_CORAL: shield, layout.CREST_CORAL + 1: (np.asarray(branch) > 127) & shield,
            layout.CREST_SKY: disc, layout.CREST_SKY + 1: (wing | body | waves) & disc}


def glyphs(engine, cell=128):
    font = ImageFont.truetype(os.path.join(engine, ENGINE_FONTS, "Roboto-BoldCondensed.ttf"), 700)
    sheet = np.zeros((cell * layout.GLYPH_CELLS,) * 2)
    fine = cell * 2
    shapes = {i: glyph(font, letter, fine) for i, letter in enumerate(layout.GLYPHS)}
    shapes.update(crest_shapes(fine))
    for i, mask in shapes.items():
        r, c = divmod(i, layout.GLYPH_CELLS)
        soft = field(mask, layout.SPREAD * fine)
        sheet[r * cell:(r + 1) * cell, c * cell:(c + 1) * cell] = soft.reshape(cell, 2, cell, 2).mean((1, 3))
    save("T_Glyphs", sheet)


def weave(size=256, cells=16):
    """Knitted cloth: rows of small V-shaped stitches with a fine mesh of holes. Height in the alpha channel."""
    y, x = np.mgrid[:size, :size] / size * cells
    u, v = x % 1 - 0.5, (y + 0.55 * np.abs(x % 1 - 0.5) * 2) % 1 - 0.5
    stitch = np.sqrt(np.clip(1 - (v / 0.46) ** 2, 0, 1)) * (0.65 + 0.35 * np.cos(u * 2 * np.pi * 1.0))
    hole = np.exp(-(((x + 0.5) % 2 - 1) ** 2 + ((y + 0.5) % 2 - 1) ** 2) / 0.03)
    height = blurred(np.clip(stitch - 0.8 * hole, 0, 1), 1)
    save("T_Weave", np.dstack([encoded(relief(height * 5, 0.55)), height]))


def noise(size, cells, seed):
    """Smooth random values around zero, with cells = (down, across) bumps per side. Wraps at the edges."""
    grid = np.random.default_rng(seed).normal(size=cells)
    y, x = np.arange(size) / size * cells[0], np.arange(size) / size * cells[1]
    iy, ix = y.astype(int), x.astype(int)
    fy, fx = smoothstep(0, 1, y - iy)[:, None], smoothstep(0, 1, x - ix)[None]
    at = lambda a, b: grid[np.ix_((iy + a) % cells[0], (ix + b) % cells[1])]
    return (at(0, 0) * (1 - fx) + at(0, 1) * fx) * (1 - fy) + (at(1, 0) * (1 - fx) + at(1, 1) * fx) * fy


def rolls(x, y, corner, middle, seed, narrow=0.30, long=26.0, reach=34.0):
    """Folds of cloth that run away from a corner where it is pulled, in cm of height: narrow is their width in radians."""
    dx, dy = x - corner[0], y - corner[1]
    r, a = np.hypot(dx, dy), np.arctan2(dy, -dx if corner[0] > middle else dx)  # 0 towards the panel's middle, pi/2 down
    down = smoothstep(-0.9, 0.5, a)
    a = a + 0.13 * np.sin(r / 6.0 + seed)  # they waver
    grid = np.random.default_rng(seed).uniform(-1, 1, (32, 64))
    u, v = (a + np.pi) / narrow, r / long + 0.7 * np.sin(a * 5 + seed)
    v = v - v.min()
    iu, iv = u.astype(int), v.astype(int)
    fu, fv = smoothstep(0, 1, u - iu), smoothstep(0, 1, v - iv)
    at = lambda i, j: grid[(iv + i) % 32, (iu + j) % 64]
    n = (at(0, 0) * (1 - fu) + at(0, 1) * fu) * (1 - fv) + (at(1, 0) * (1 - fu) + at(1, 1) * fu) * fv
    width = np.minimum(r * narrow, 6.0)
    return (0.85 * n - 0.3 * np.exp(-(n / 0.25) ** 2)) * 0.16 * width * down * smoothstep(3, 9, r) * smoothstep(reach, reach * 0.4, r)


def creases(x, y):
    """The folds of a worn shirt and shorts: from the armpits towards the belly, a few at the shoulders, and from the crotch across the thighs."""
    out = np.zeros_like(x)

    def add(panel, corners, seed, **shape):
        left, top, right, bottom = layout.BOX[panel]
        size = len(x) / layout.ATLAS
        part = np.s_[int(top * size):int(bottom * size), int(left * size):int(right * size)]
        for k, corner in enumerate(corners):
            place = layout.PLACE[panel][0] + corner[0], layout.PLACE[panel][1] + corner[1]
            out[part] += rolls(x[part], y[part], place, layout.PLACE[panel][0], seed + k, **shape)
    add(layout.SHIRT_FRONT, ((-26, 23), (26, 23)), 3, reach=52.0)
    add(layout.SHIRT_FRONT, ((-34, 56), (34, 56)), 5, narrow=0.2, reach=44.0)
    add(layout.SHIRT_BACK, ((-24, 23), (24, 23)), 7, reach=52.0)
    add(layout.SHIRT_BACK, ((-34, 52), (34, 52)), 9, narrow=0.2, reach=46.0)
    for panel, seed in ((layout.SLEEVE_L, 11), (layout.SLEEVE_R, 13)):
        add(panel, ((-17, 10), (17, 10)), seed, reach=26.0)
    for panel, seed in ((layout.SHORTS_L, 15), (layout.SHORTS_R, 17)):
        add(panel, ((-34, -84), (34, -84)), seed, reach=46.0)
    return out


def kit_maps(name, coarse, coarse_normals, fine, fine_normals, size=2048):
    """Bakes the draped folds and draws hems, seams, ribs and laces. fine carries marks from kit.marked and a sole mask."""
    owner, where = cover(fine.A["uv"], fine.T, size)
    covered = owner >= 0
    marks = np.full((size, size, 4), 99.0)
    marks[..., 3] = 0
    marks[covered] = (fine.A["marks"][fine.T[owner[covered]]] * where[covered][..., None]).sum(1)
    hem, collar, seam, depth = np.moveaxis(marks, -1, 0)
    y, x = (np.mgrid[:size, :size] + 0.5) / size * layout.ATLAS
    inside = lambda *panels: np.logical_or.reduce([(x > l) & (y > t) & (x < r) & (y < b) for l, t, r, b in (layout.BOX[p] for p in panels)])
    cloth = inside(layout.SHIRT_FRONT, layout.SHIRT_BACK, layout.SLEEVE_L, layout.SLEEVE_R, layout.SHORTS_L, layout.SHORTS_R)
    sleeve, sock = inside(layout.SLEEVE_L, layout.SLEEVE_R), inside(layout.SOCK_L, layout.SOCK_R)
    boot, glove = inside(layout.BOOT_L, layout.BOOT_R), inside(layout.GLOVE_L, layout.GLOVE_R)

    # Heights in cm of cloth.
    ribs = 0.035 * np.sin(x * 2 * np.pi / 0.34)
    band = smoothstep(2.0, 1.85, collar)
    band = band * (blurred(band, 6) > 0.4)  # drops specks where the cloth overlaps itself at the shoulder
    height = np.where(cloth, 0.05 * smoothstep(2.05, 1.95, hem) - 0.03 * np.exp(-((hem - 1.95) / 0.06) ** 2) - 0.05 * np.exp(-(seam / 0.09) ** 2), 0)
    height += band * (0.09 + ribs) * cloth
    crease = creases(x, y) * cloth * smoothstep(0.5, 6, collar) * smoothstep(-0.5, 3, hem)
    height += crease
    top = layout.PLACE[layout.SOCK_L][1] - 46.4  # the turnover's upper edge
    turnover = sock * smoothstep(top + 4.7, top + 4.5, y)
    ankle = sock * smoothstep(top + 28, top + 37, y)
    height += sock * 0.5 * ribs + turnover * 0.05 + ankle * 0.12 * noise(size, (170, 24), 3)
    across = np.where(x < layout.BOX[layout.BOOT_R][0], x - layout.PLACE[layout.BOOT_L][0], layout.PLACE[layout.BOOT_R][0] - x) - 13.5
    along = y - layout.PLACE[layout.BOOT_L][1]
    lace = boot * (np.abs(across) < 1.9) * (along > 1.2) * (along < 9.5) * smoothstep(0.3, 0.22, np.abs((along + 0.12 * np.abs(across)) % 1.35 - 0.67))
    tongue = boot * (np.abs(across) < 2.3) * (along < 9.8)
    height += lace * 0.12 - boot * 0.04 * np.exp(-((np.abs(across) - 2.3) / 0.1) ** 2) * (along < 9.8)
    grip = boot * (np.abs(across) < 8) * (along > 12) * np.abs(((along + np.abs(across) * 0.25) % 0.7) - 0.35) * 0.09
    height += grip
    u = x - np.where(x < layout.BOX[layout.GLOVE_R][0], layout.PLACE[layout.GLOVE_L][0], layout.PLACE[layout.GLOVE_R][0])
    v = y - layout.PLACE[layout.GLOVE_L][1]
    palm, cuff = glove * (u > 0), glove * smoothstep(-0.4, -0.7, v)
    pads = glove * (u < 0) * (v > 1.5) * smoothstep(0.35, 0.6, np.abs((v - 1.2) % 2.6 - 1.3))
    height += pads * 0.12 + cuff * 0.6 * ribs + palm * 0.02 * noise(size, (400, 400), 5)

    base, both = folds(coarse, coarse_normals, fine, fine_normals, size)
    base = fill(base, both)
    normals = layered(base, relief(height * size / layout.ATLAS, 1.0))
    save(name + "_N", encoded(normals))
    sole = np.zeros((size, size))
    sole[covered] = (fine.A["sole"][fine.T[owner[covered]]][..., 0] * where[covered]).sum(1)
    flash = boot * ~tongue.astype(bool) * (np.abs(across) > 3.2) * smoothstep(0.1, -0.1, np.abs((along - 6 - (np.abs(across) - 3) * 0.55) - 2) - 1.0)
    trim = np.maximum.reduce([band * cloth, sleeve * smoothstep(1.98, 1.9, hem), turnover, lace, flash, palm, cuff, pads * (np.abs(u + 6) < 2.6) * (v > 3) * (v < 8.2)])
    shade = np.clip(1 - 0.55 * np.clip(depth, -0.2, 1.0) - 0.5 * np.clip(-crease, 0, 0.5) - 0.35 * np.exp(-(seam / 0.12) ** 2) * cloth - 0.3 * (tongue - lace).clip(0, 1), 0.3, 1)
    save(name + "_M", fill(np.dstack([shade, trim, sole * boot]), covered))
