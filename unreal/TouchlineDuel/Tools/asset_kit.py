# Shared helpers for the scripts that build stadium assets inside the editor.
import math
import unreal

PATH = "/Game/Touchline"
mel = unreal.MaterialEditingLibrary
eal = unreal.EditorAssetLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()
F1, F2, F3, F4 = (getattr(unreal.CustomMaterialOutputType, "CMOT_FLOAT%d" % n) for n in (1, 2, 3, 4))
P = unreal.MaterialProperty


def sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def unit(a):
    size = math.sqrt(dot(a, a)) or 1.0
    return (a[0] / size, a[1] / size, a[2] / size)


class Mesh:
    """Collects triangles per material slot and saves them as one static mesh."""

    def __init__(self, *slots):
        self.slots = slots  # materials
        self.tint = (1.0, 1.0, 1.0, 1.0)  # vertex colour of what is added next
        self.parts = [([], [], [], [], [], []) for _ in slots]  # points, normals, uv0, uv1, colours, triangles

    def add(self, slot, points, normals, triangles, uv0=None, uv1=None, colors=None):
        pts, nrm, a, b, col, tri = self.parts[slot]
        first = len(pts)
        pts += points
        nrm += normals
        a += uv0 or [(0.0, 0.0)] * len(points)
        b += uv1 or [(0.0, 0.0)] * len(points)
        col += colors or [self.tint] * len(points)
        for t in triangles:
            # Unreal's front faces wind clockwise.
            facing = dot(cross(sub(points[t[2]], points[t[0]]), sub(points[t[1]], points[t[0]])), normals[t[0]])
            t = t if facing >= 0 else (t[0], t[2], t[1])
            tri.append((t[0] + first, t[1] + first, t[2] + first))

    def quad(self, slot, a, b, c, d, out, uvs=((0, 0), (1, 0), (1, 1), (0, 1))):
        """Corners in order around the face; `out` is any vector on its visible side."""
        n = unit(cross(sub(b, a), sub(c, a)))
        if dot(n, out) < 0:
            n = (-n[0], -n[1], -n[2])
        self.add(slot, [a, b, c, d], [n] * 4, [(0, 1, 2), (0, 2, 3)], uv0=[tuple(map(float, u)) for u in uvs])

    def box(self, slot, lo, hi, at=lambda p: p):
        """Axis-aligned box, optionally passed through a mapping."""
        c = [(x, y, z) for x in (lo[0], hi[0]) for y in (lo[1], hi[1]) for z in (lo[2], hi[2])]
        mid = tuple((lo[i] + hi[i]) / 2 for i in range(3))
        for face in ((0, 1, 3, 2), (4, 5, 7, 6), (0, 1, 5, 4), (2, 3, 7, 6), (0, 2, 6, 4), (1, 3, 7, 5)):
            corners = [c[i] for i in face]
            middle = tuple(sum(p[i] for p in corners) / 4 for i in range(3))
            far = tuple(middle[i] + (middle[i] - mid[i]) for i in range(3))
            self.quad(slot, *[at(p) for p in corners], sub(at(far), at(mid)))

    def tube(self, slot, a, b, radius, sides=6):
        axis = unit(sub(b, a))
        u = unit(cross(axis, (0, 0, 1) if abs(axis[2]) < 0.9 else (1, 0, 0)))
        v = cross(axis, u)
        points, normals, triangles = [], [], []
        for i in range(sides):
            t = 2 * math.pi * i / sides
            n = tuple(u[k] * math.cos(t) + v[k] * math.sin(t) for k in range(3))
            for end in (a, b):
                points.append(tuple(end[k] + n[k] * radius for k in range(3)))
                normals.append(n)
            j = (i + 1) % sides
            triangles += [(2 * i, 2 * i + 1, 2 * j + 1), (2 * i, 2 * j + 1, 2 * j)]
        self.add(slot, points, normals, triangles)

    def save(self, name, nanite=True):
        mesh = unreal.new_object(unreal.DynamicMesh)
        for slot, (pts, nrm, a, b, col, tri) in enumerate(self.parts):
            if not tri:
                continue
            buffers = unreal.GeometryScriptSimpleMeshBuffers()
            buffers.set_editor_property("vertices", [unreal.Vector(*p) for p in pts])
            buffers.set_editor_property("normals", [unreal.Vector(*n) for n in nrm])
            buffers.set_editor_property("uv0", [unreal.Vector2D(*t) for t in a])
            buffers.set_editor_property("uv1", [unreal.Vector2D(*t) for t in b])
            buffers.set_editor_property("vertex_colors", [unreal.LinearColor(*c) for c in col])
            buffers.set_editor_property("triangles", [unreal.IntVector(*t) for t in tri])
            unreal.GeometryScript_MeshEdits.append_buffers_to_mesh(mesh, buffers, material_id=slot)
        full = PATH + "/" + name
        if eal.does_asset_exist(full):
            eal.delete_asset(full)
        options = unreal.GeometryScriptCreateNewStaticMeshAssetOptions()
        options.set_editor_property("enable_recompute_tangents", True)
        options.set_editor_property("enable_nanite", nanite)
        options.set_editor_property("enable_collision", False)
        nanite_settings = unreal.MeshNaniteSettings()
        nanite_settings.set_editor_property("enabled", nanite)
        options.set_editor_property("nanite_settings", nanite_settings)
        asset, outcome = unreal.GeometryScript_NewAssetUtils.create_new_static_mesh_asset_from_mesh(mesh, full, options)
        asset.set_editor_property("static_materials", [
            unreal.StaticMaterial(material_interface=m, material_slot_name="Slot%d" % i) for i, m in enumerate(self.slots)])
        eal.save_asset(full, only_if_is_dirty=False)
        unreal.log("Created %s: %d triangles" % (full, sum(len(part[5]) for part in self.parts)))
        return asset


class Material:
    def __init__(self, name, **properties):
        self.full = PATH + "/" + name
        if eal.does_asset_exist(self.full):
            eal.delete_asset(self.full)
        self.m = tools.create_asset(name, PATH, unreal.Material, unreal.MaterialFactoryNew())
        self.m.set_editor_property("used_with_instanced_static_meshes", True)
        self.m.set_editor_property("used_with_nanite", True)
        for key, value in properties.items():
            self.m.set_editor_property(key, value)
        self.y = 0

    def node(self, cls, **properties):
        self.y += 120
        n = mel.create_material_expression(self.m, cls, -700, self.y)
        for key, value in properties.items():
            n.set_editor_property(key, value)
        return n

    def color(self, name, default):
        return self.node(unreal.MaterialExpressionVectorParameter, parameter_name=name, default_value=unreal.LinearColor(*default, 1.0))

    def scalar(self, name, default):
        return self.node(unreal.MaterialExpressionScalarParameter, parameter_name=name, default_value=default)

    def custom_data(self, index):
        return self.node(unreal.MaterialExpressionPerInstanceCustomData, data_index=index)

    def world(self):
        return self.node(unreal.MaterialExpressionWorldPosition)

    def time(self):
        return self.node(unreal.MaterialExpressionTime)

    def uv(self, index):
        return self.node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=index)

    def wire(self, source, target, pin=""):
        """`source` is a node, or a (node, output name) pair."""
        node, output = source if isinstance(source, tuple) else (source, "")
        if not mel.connect_material_expressions(node, output, target, pin):
            raise RuntimeError("cannot connect %s to %s" % (output or node.get_name(), pin))

    def pixel(self, source):
        """Evaluates `source` in the vertex shader and hands it to the pixel shader."""
        n = self.node(unreal.MaterialExpressionVertexInterpolator)
        self.wire(source, n)
        return n

    def sample(self, texture, uv, srgb=True):
        kind = unreal.MaterialSamplerType
        n = self.node(unreal.MaterialExpressionTextureSample, texture=texture,
                      sampler_type=kind.SAMPLERTYPE_COLOR if srgb else kind.SAMPLERTYPE_LINEAR_COLOR)
        self.wire(uv, n, "UVs")
        return n

    def hlsl(self, code, out_type, outputs=None, **inputs):
        pins = []
        for key in inputs:
            pin = unreal.CustomInput()
            pin.set_editor_property("input_name", key)
            pins.append(pin)
        extra = []
        for key, kind in (outputs or {}).items():
            pin = unreal.CustomOutput()
            pin.set_editor_property("output_name", key)
            pin.set_editor_property("output_type", kind)
            extra.append(pin)
        n = self.node(unreal.MaterialExpressionCustom, inputs=pins, output_type=out_type, additional_outputs=extra,
                      code=code)
        for key, source in inputs.items():
            self.wire(source, n, key)
        return n

    def out(self, source, prop):
        if isinstance(source, (int, float)):
            source = self.node(unreal.MaterialExpressionConstant, r=source)
        node, output = source if isinstance(source, tuple) else (source, "")
        if not mel.connect_material_property(node, output, prop):
            raise RuntimeError("cannot connect to %s" % prop)

    def save(self):
        mel.recompile_material(self.m)
        eal.save_asset(self.full, only_if_is_dirty=False)
        unreal.log("Created " + self.full)
        return self.m
