"""Builds the footballers' meshes and textures: python -m players FOLDER ENGINE STEPS, with steps out of kit, paint and people."""
import json
import os
import sys
import numpy as np
from . import boots, hair, kit, store, textures
from .heads import Heads
from .layout import BOOT_L, BOOT_R
from .mesh import Mesh, closest_on_surface, join, nearest, smoothstep, unit
from .people import PEOPLE
from .rig import collapse, dense, main_bones, rebind, spread_twist
from .simplify import simplify
from .skin import FaceMap, paint

SKIN, KIT, EYE, HAIR = "Skin", "Kit", "Eye", "Hair"
KIT_SIZES, LIMB_SIZES = (2800, 1000), (1700, 520, 220)  # triangles, for the levels of detail that are simplified
LAYERS = (12, 5, 1, 1)  # shells of hair per level of detail
HEADS = ((0, 1), (2, 2), (3, 3), (3, 3))  # which of heads.LEVELS shows the face, and which the hair grows on


def bare_body():
    """The MetaHuman body on the game's bind pose, as (mesh with texture seams, welded mesh, rig)."""
    _, game = store.load_mesh("mannequin")
    mesh, source = store.load_mesh("m_med_nrw_body_mocap")
    del mesh.A["source"]
    joined, index = mesh.weld()
    label = joined.parts()
    mesh = mesh.keep((label[index] == np.bincount(label).argmax())[mesh.T].all(1))  # drops the shoes' toe caps
    mesh.A["W"] = collapse(mesh.A["W"], source, game, main_bones(game))
    rebind(mesh, source, game)
    return mesh, mesh.weld()[0], game


def eased(low, high, top, more):
    """How much larger than it hangs a garment is cut: top at the shoulders or waist, more further down."""
    return lambda P: np.stack([top + more * (1 - smoothstep(low, high, P[:, 2]))] * 2 + [1.02 + 0 * P[:, 2]], 1)


def tied(shirt, shorts, body):
    """Lets the shirt's tail bend with the shorts below it, so that a raised thigh lifts the cloth and does not come through."""
    corners, share, _ = closest_on_surface(shirt.P, shorts.P, shorts.T)
    like = ((1 - smoothstep(93, 106, shirt.P[:, 2])) * (body.armness(shirt) < 0.5))[:, None]  # a long sleeve hangs as low
    shirt.A["W"] = shirt.A["W"] * (1 - like) + (shorts.A["W"][corners] * share[..., None]).sum(1) * like


def dress(body, keeper):
    """All garments, each as a list of meshes from coarse to fine."""
    calm = body.mesh.copy()
    calm.P = calm.smoothed(calm.P, 3)
    legs = calm.keep((np.abs(calm.P[:, 0]) < 30)[calm.T].all(1) & ((calm.P[:, 2] > 48) & (calm.P[:, 2] < 104))[calm.T].all(1))
    shorts = kit.settle(kit.shorts(body), legs, lambda P: smoothstep(91, 94, P[:, 2]), eased(76, 94, 1.0, 0.05))
    under = calm.copy()
    under = under.keep((np.abs(under.P[:, 0]) < 60)[under.T].all(1) & ((under.P[:, 2] > 94) & (under.P[:, 2] < 150))[under.T].all(1))
    under = join([Mesh(under.P, under.T), Mesh(shorts[-1].P, shorts[-1].T).weld()[0]])
    collar = lambda P: np.where(P[:, 2] > 128, 1 - smoothstep(0.5, 3.0, kit.neckline(P)), 0.0)
    shirt = kit.settle(kit.shirt(body, keeper), under, collar, eased(98, 124, 1.012, 0.05))
    socks = kit.refined(kit.socks(body))
    shoes = [boots.boots(body, (BOOT_L, BOOT_R), rings=12, columns=14, studs=False), boots.boots(body, (BOOT_L, BOOT_R))]
    garments = [shirt, shorts, socks, shoes] + ([kit.refined(kit.gloves(body))] if keeper else [])
    shirt[-1].P += shirt[-1].weld()[0].normals()[shirt[-1].weld()[1]] * 0.4 * ((1 - smoothstep(92, 98, shirt[-1].P[:, 2])) * (body.armness(shirt[-1]) < 0.5))[:, None]
    out = [[kit.placed(m) for m in kit.marked(garment)] for garment in garments]
    for stage in out[0]:
        tied(stage, shorts[-1], body)
    out[1] = [m.keep((m.P[:, 2] < 92)[m.T].all(1)) for m in out[1]]  # the waist never shows, but would come through a bent belly
    return out


def section(parts, rig):
    """One mesh from several, with weights for the twist bones, and its normals, smooth across texture seams."""
    out = join([Mesh(p.P, p.T, {k: p.A[k] for k in ("uv", "W", "marks", "sole") if all(k in q.A for q in parts)}) for p in parts])
    out.A["W"] = spread_twist(out.A["W"], out.P, rig)
    joined, index = out.weld()
    return out, joined.normals()[index]


def make_kit(skin, body, rig):
    """The outfield player's and the keeper's kit, and the skin that each leaves bare."""
    for name, keeper in (("T_Kit", False), ("T_KitLong", True)):
        garments = dress(body, keeper)
        near = section([g[min(1, len(g) - 1)] for g in garments], rig)
        far = join([Mesh(g[0].P, g[0].T, {k: g[0].A[k] for k in ("uv", "W")}) for g in garments])
        for level, part in enumerate([near, section([far], rig)] + [section([simplify(far, n)], rig) for n in KIT_SIZES]):
            store.save_section("%s_%d" % ("keeper" if keeper else "kit", level), *part, KIT)
        textures.kit_maps(name, *near, *section([g[-1] for g in garments], rig))
        z = skin.P[:, 2]
        arm = (body.armness(skin) > 0.5) & (body.along(skin.P, "upperarm", "lowerarm") > 0.55)
        bare = skin.keep((((z > 43) & (z < 64)) | (arm & (not keeper)))[skin.T].all(1))
        bare.A["uv"] = bare.A["uv"] * [0.5, 1]
        for level, part in enumerate([bare] + [simplify(bare, n // (3 if keeper else 1)) for n in LIMB_SIZES]):
            store.save_section("%s_%d" % ("knees" if keeper else "limbs", level), *section([part], rig), SKIN)


def tuck(head, normals, level, shirt, rig):
    """Moves the neck and chest under the shirt, lets them bend like it, and drops what lies deep below it."""
    a = store.read("%s_%d" % (shirt, level))[1]
    P, T = a["points"].reshape(-1, 3).astype(float), a["triangles"].reshape(-1, 3)
    used, T = np.unique(T[(P[T][..., 2] > 122).all(1)], return_inverse=True)
    cloth = Mesh(P[used], T.reshape(-1, 3), {"n": a["normals"].reshape(-1, 3)[used], "W": dense(a["bone"].reshape(len(P), -1)[used], a["share"].reshape(len(P), -1)[used], len(rig.names))}).weld()[0]
    low = np.nonzero(head.P[:, 2] < 146)[0]
    corners, share, apart = closest_on_surface(head.P[low], cloth.P, cloth.T)
    at = lambda values: (values[corners] * share[..., None]).sum(1)
    Q, N = at(cloth.P), unit(at(cloth.A["n"]))
    opening = cloth.P[cloth.boundary() & (cloth.P[:, 2] > 130) & (np.abs(cloth.P[:, 0]) < 13)]
    inside = at(nearest(cloth.P, opening)[1])[:, 0]  # how far under the cloth, measured from the collar
    out = ((head.P[low] - Q) * N).sum(1)
    head.P[low] -= N * (np.maximum(out + 1.1 + 0.3 * level, 0) * smoothstep(0.0, 0.5, inside))[:, None]
    like = (1 - smoothstep(1.0, 5.0, apart))[:, None]
    head.A["W"][low] = head.A["W"][low] * (1 - like) + at(cloth.A["W"]) * like
    hidden = np.zeros(len(head.P), bool)
    hidden[low] = inside > 2.5
    shown = ~hidden[head.T].all(1)
    return head.keep(shown), normals[np.unique(head.T[shown])]


def make_person(person, heads, face):
    """Face, eyes and hair of one player at every level of detail."""
    levels = heads.build(person.shape(heads))
    for level, (seen, root) in enumerate(HEADS):
        mesh, normals = levels[seen]["head"]
        shown = ((mesh.P[:, 2] > 134) & (np.abs(mesh.P[:, 0]) < 12))[mesh.T].all(1)
        used = np.unique(mesh.T[shown])
        head, normals = mesh.keep(shown), normals[used]
        if level == 3:
            head.A["n"] = normals
            head = simplify(head, 420)
            normals = head.A.pop("n")
        head, normals = tuck(head, normals, level, "keeper" if person.number % 11 == 0 else "kit", heads.game)
        head.A["uv"] = head.A["uv"] * [0.5, 1]
        store.save_section("face_%02d_%d" % (person.number, level), head, normals, SKIN)
        store.save_section("eyes_%02d_%d" % (person.number, level), *levels[seen]["eyes"], EYE)
        base, up = levels[root]["head"]
        grown = [hair.grow(base, up, face, person.style, LAYERS[level], person.recede, person.thicker)] if person.style else []
        if person.beard:
            grown.append(hair.beard(base, up, face, person.beard, max(LAYERS[level] // 2, 1), person.reach))
        if person.style == "tied":
            grown.append(hair.bun(base, up, face))
        if level == 0:
            grown.append(hair.lashes(*levels[seen]["lashes"]))
        if grown:
            store.save_section("hair_%02d_%d" % (person.number, level), join([m for m, _ in grown]), np.concatenate([n for _, n in grown]), HAIR)


def plan():
    """What the editor makes of the files: textures with their kind of compression, meshes with their sections, and looks."""
    meshes, looks = {}, {}
    for p in PEOPLE:
        keeper = p.number % 11 == 0
        meshes["SKM_Player_%02d" % p.number] = [
            ["%s_%d" % ("knees" if keeper else "limbs", level), "face_%02d_%d" % (p.number, level), "%s_%d" % ("keeper" if keeper else "kit", level), "eyes_%02d_%d" % (p.number, level)]
            + ["hair_%02d_%d" % (p.number, level)] * (p.style is not None or p.beard > 0 or level == 0) for level in range(len(HEADS))]
        looks["%02d" % p.number] = {
            SKIN: {"Tone": p.tone, "HairColor": p.hair, "Scalp": {None: 0.3, "buzz": 0.85}.get(p.style, 0.95), "Stubble": p.stubble, "Reach": p.reach, "Brow": p.brow, "Recede": p.recede, "Freckles": p.freckles},
            EYE: {"Iris": p.iris, "Tone": p.tone, "Phase": p.number * 0.37 % 1}, HAIR: {"HairColor": p.hair, "TipColor": p.tips}, KIT: {"Keeper": keeper}}
    kinds = {"T_Glyphs": "GRAYSCALE", "T_Weave": "MASKS", "T_Kit_N": "NORMALMAP", "T_Kit_M": "MASKS", "T_KitLong_N": "NORMALMAP", "T_KitLong_M": "MASKS",
             "T_Skin_D": "DEFAULT", "T_Skin_N": "NORMALMAP", "T_Skin_M": "MASKS", "T_SkinMicroNormal": "NORMALMAP", "T_Face": "BC7", "T_Hair": "BC7", "T_Eye": "DEFAULT"}
    return {"textures": kinds, "meshes": meshes, "looks": looks}


def main():
    store.folder, engine, steps = sys.argv[1], sys.argv[2], sys.argv[3:]
    skin, joined, rig = bare_body()
    if "kit" in steps:
        make_kit(skin, kit.Body(joined, rig), rig)
    if "paint" in steps or "people" in steps:
        heads = Heads(engine, rig)
        face = FaceMap(heads)
    if "paint" in steps:
        textures.glyphs(engine)
        textures.weave()
        paint(face)
    if "people" in steps:
        for person in PEOPLE:
            make_person(person, heads, face)
    with open(os.path.join(store.folder, "players.json"), "w") as out:
        json.dump(plan(), out)


main()
