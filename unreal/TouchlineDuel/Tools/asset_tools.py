"""Shared by the make_*.py scripts that generate the pitch's assets inside the editor: textures, materials, meshes."""
import math
import os
import unreal

PATH = "/Game/Touchline"
SRC = os.path.join(os.path.dirname(os.path.abspath(__file__)), "textures")
mel = unreal.MaterialEditingLibrary
eal = unreal.EditorAssetLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()
F1, F2, F3 = (getattr(unreal.CustomMaterialOutputType, "CMOT_FLOAT%d" % i) for i in (1, 2, 3))
P = unreal.MaterialProperty


def fresh(name):
    """Path for a new asset, after removing the old one."""
    full = PATH + "/" + name
    if eal.does_asset_exist(full):
        eal.delete_asset(full)
    return full


def texture(name, srgb=False):
    task = unreal.AssetImportTask()
    task.filename = os.path.join(SRC, name + ".png")
    task.destination_path = PATH
    task.automated = True
    task.replace_existing = True
    tools.import_asset_tasks([task])
    tex = unreal.load_asset(PATH + "/" + name)
    tex.set_editor_property("srgb", srgb)
    tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_BC7)
    eal.save_asset(PATH + "/" + name)
    return tex


class Material:
    """A material whose maths is written in HLSL rather than drawn as a graph."""

    def __init__(self, name, **properties):
        self.full = fresh(name)
        self.m = tools.create_asset(name, PATH, unreal.Material, unreal.MaterialFactoryNew())
        for key, value in properties.items():
            self.m.set_editor_property(key, value)
        self.y = 0

    def node(self, kind, **properties):
        self.y += 140
        n = mel.create_material_expression(self.m, getattr(unreal, "MaterialExpression" + kind), -700, self.y)
        for key, value in properties.items():
            n.set_editor_property(key, value)
        return n

    def tex(self, asset, srgb=False):
        kind = unreal.MaterialSamplerType.SAMPLERTYPE_COLOR if srgb else unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR
        return self.node("TextureObject", texture=asset, sampler_type=kind)

    def hlsl(self, code, returns, inputs, outputs=None, shared=""):
        """`outputs` maps the names of extra results to their types. An input is a node, or a node and its output."""
        n = self.node("Custom", code=code, output_type=returns, preamble=shared)
        pins = []
        for key in inputs:
            pin = unreal.CustomInput()
            pin.set_editor_property("input_name", key)
            pins.append(pin)
        n.set_editor_property("inputs", pins)
        extra = []
        for key, kind in (outputs or {}).items():
            pin = unreal.CustomOutput()
            pin.set_editor_property("output_name", key)
            pin.set_editor_property("output_type", kind)
            extra.append(pin)
        n.set_editor_property("additional_outputs", extra)
        for key, source in inputs.items():
            source, output = source if isinstance(source, tuple) else (source, "")
            self.link(source, n, key, output)
        return n

    def link(self, source, target, pin="", output=""):
        if not mel.connect_material_expressions(source, output, target, pin):
            raise RuntimeError("no pin %s, but %s" % (pin, mel.get_material_expression_input_names(target)))

    def out(self, prop, source, output=""):
        if isinstance(source, (int, float)):
            source = self.node("Constant", r=source)
        elif isinstance(source, tuple):
            source = self.node("Constant3Vector", constant=unreal.LinearColor(*source, 1.0))
        if not mel.connect_material_property(source, output, prop):
            raise RuntimeError("cannot connect %s to %s" % (output, prop))

    def save(self):
        errors = mel.recompile_material(self.m)
        if errors:
            raise RuntimeError("%s: %s" % (self.full, errors))
        eal.save_asset(self.full)
        unreal.log("Created " + self.full)
        return self.m


def add(a, b, scale=1.0):
    return tuple(x + y * scale for x, y in zip(a, b))


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def unit(a):
    size = math.sqrt(sum(x * x for x in a)) or 1.0
    return tuple(x / size for x in a)


class Mesh:
    """A static mesh put together from plain lists of vertices, in centimetres. Slots are its materials, in order."""

    def __init__(self, *slots):
        self.slots = slots  # (name, material)
        self.parts = [dict(vertices=[], normals=[], uv0=[], vertex_colors=[], triangles=[]) for _ in slots]

    def patch(self, points, normals, uvs, triangles, slot=0, colour=(1, 1, 1, 1)):
        """Triangles wind clockwise seen from outside."""
        part = self.parts[slot]
        first = len(part["vertices"])
        part["vertices"] += [unreal.Vector(*p) for p in points]
        part["normals"] += [unreal.Vector(*n) for n in normals]
        part["uv0"] += [unreal.Vector2D(*uv) for uv in uvs]
        colours = colour if isinstance(colour, list) else [colour] * len(points)
        part["vertex_colors"] += [unreal.LinearColor(*c) for c in colours]
        part["triangles"] += [unreal.IntVector(a + first, b + first, c + first) for a, b, c in triangles]

    def tube(self, path, radius, sides=16, slot=0, **more):
        """Round bar along a path of points, closed at both ends."""
        points, normals, uvs, triangles = [], [], [], []
        side = None
        for i, p in enumerate(path):
            along = unit(add(path[min(i + 1, len(path) - 1)], path[max(i - 1, 0)], -1.0))
            side = unit(cross(along, (0, 0, 1) if abs(along[2]) < 0.99 else (0, 1, 0))) if side is None \
                else unit(add(side, along, -sum(a * b for a, b in zip(side, along))))
            up = cross(side, along)
            for k in range(sides + 1):
                a = 2 * math.pi * k / sides
                n = add(tuple(x * math.cos(a) for x in side), up, math.sin(a))
                points.append(add(p, n, radius))
                normals.append(n)
                uvs.append((k / sides, i / (len(path) - 1)))
        ring = sides + 1
        for i in range(len(path) - 1):
            for k in range(sides):
                a, b = i * ring + k, (i + 1) * ring + k
                triangles += [(a, a + 1, b), (a + 1, b + 1, b)]
        for end, inner in ((0, 1), (len(path) - 1, len(path) - 2)):
            out = unit(add(path[end], path[inner], -1.0))
            middle = len(points)
            points += [path[end]] + points[end * ring:end * ring + ring]
            normals += [out] * (ring + 1)
            uvs += [(0.5, 0.5)] * (ring + 1)
            for k in range(middle + 1, middle + ring):
                triangles.append((middle, k + 1, k) if end == 0 else (middle, k, k + 1))
        self.patch(points, normals, uvs, triangles, slot, **more)

    def sphere(self, centre, radius, sides=32, slot=0, **more):
        points, normals, uvs, triangles = [], [], [], []
        rings = sides // 2
        for i in range(rings + 1):
            for k in range(sides + 1):
                a, b = math.pi * i / rings, 2 * math.pi * k / sides
                n = (math.sin(a) * math.cos(b), math.sin(a) * math.sin(b), math.cos(a))
                points.append(add(centre, n, radius))
                normals.append(n)
                uvs.append((k / sides, i / rings))
        for i in range(rings):
            for k in range(sides):
                a, b = i * (sides + 1) + k, (i + 1) * (sides + 1) + k
                triangles += [(a, a + 1, b), (a + 1, b + 1, b)]
        self.patch(points, normals, uvs, triangles, slot, **more)

    def box(self, centre, size, slot=0, turn=(0, 0, 0), **more):
        """`turn` is roll, pitch and yaw in degrees."""
        spin = unreal.Rotator(*turn)
        for axis in range(3):
            for sign in (-1, 1):
                u, v = (axis + 1) % 3, (axis + 2) % 3
                corners = []
                for a, b in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
                    p = [0, 0, 0]
                    p[axis], p[u], p[v] = sign * size[axis] / 2, a * size[u] / 2, b * size[v] / 2
                    q = spin.transform_vector(unreal.Vector(*p)) if any(turn) else unreal.Vector(*p)
                    corners.append(add(centre, (q.x, q.y, q.z)))
                n = [0, 0, 0]
                n[axis] = sign
                q = spin.transform_vector(unreal.Vector(*n)) if any(turn) else unreal.Vector(*n)
                faces = [(0, 2, 1), (0, 3, 2)] if sign > 0 else [(0, 1, 2), (0, 2, 3)]
                self.patch(corners, [(q.x, q.y, q.z)] * 4, [(0, 0), (1, 0), (1, 1), (0, 1)], faces, slot, **more)

    def save(self, name, nanite=True, **settings):
        """`settings` are extra Nanite settings."""
        mesh = unreal.new_object(unreal.DynamicMesh)
        for i, part in enumerate(self.parts):
            buffers = unreal.GeometryScriptSimpleMeshBuffers()
            for key, value in part.items():
                buffers.set_editor_property(key, value)
            unreal.GeometryScript_MeshEdits.append_buffers_to_mesh(mesh, buffers, i)
        options = unreal.GeometryScriptCreateNewStaticMeshAssetOptions()
        options.set_editor_property("enable_recompute_tangents", True)
        options.set_editor_property("enable_collision", False)
        options.set_editor_property("enable_nanite", nanite)
        nanite_settings = unreal.MeshNaniteSettings()
        for key, value in dict(settings, enabled=nanite).items():
            nanite_settings.set_editor_property(key, value)
        options.set_editor_property("nanite_settings", nanite_settings)
        full = fresh(name)
        asset, _ = unreal.GeometryScript_NewAssetUtils.create_new_static_mesh_asset_from_mesh(mesh, full, options)
        asset.set_editor_property("static_materials", [
            unreal.StaticMaterial(material_interface=material, material_slot_name=slot) for slot, material in self.slots])
        eal.save_asset(full)
        unreal.log("Created %s, %d triangles" % (full, sum(len(part["triangles"]) for part in self.parts)))
        return asset
