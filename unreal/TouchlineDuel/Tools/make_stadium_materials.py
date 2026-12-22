# Imports Tools/textures and (re)builds the stadium materials in /Game/Touchline.
# Run with: UnrealEditor-Cmd <uproject> -run=pythonscript -script=<this> -EnablePlugins=PythonScriptPlugin -AllowCommandletRendering
import os
import unreal

PATH = "/Game/Touchline"
SRC = os.path.join(os.path.dirname(os.path.abspath(__file__)), "textures")
mel = unreal.MaterialEditingLibrary
eal = unreal.EditorAssetLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()

def texture(name, srgb=False, normal=False):
    task = unreal.AssetImportTask()
    task.filename = os.path.join(SRC, name + ".png")
    task.destination_path = PATH
    task.automated = True
    task.replace_existing = True
    task.save = True
    tools.import_asset_tasks([task])
    tex = unreal.load_asset(PATH + "/" + name)
    tex.set_editor_property("srgb", srgb)
    if normal:
        tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_NORMALMAP)
    eal.save_asset(PATH + "/" + name)
    return tex

T = {
    "grass": texture("T_Grass_D"),
    "grassn": texture("T_Grass_N", normal=True),
    "concrete": texture("T_Concrete"),
    "ads": texture("T_AdBoard"),
}

class Mat:
    def __init__(self, name):
        full = PATH + "/" + name
        if eal.does_asset_exist(full):
            eal.delete_asset(full)
        self.full = full
        self.m = tools.create_asset(name, PATH, unreal.Material, unreal.MaterialFactoryNew())
        self.m.set_editor_property("used_with_instanced_static_meshes", True)
        self.y = 0

    def node(self, cls):
        self.y += 120
        return mel.create_material_expression(self.m, cls, -700, self.y)

    def color(self, name="Color", default=(0.5, 0.5, 0.5)):
        n = self.node(unreal.MaterialExpressionVectorParameter)
        n.set_editor_property("parameter_name", name)
        n.set_editor_property("default_value", unreal.LinearColor(*default, 1.0))
        return n

    def scalar(self, name, default):
        n = self.node(unreal.MaterialExpressionScalarParameter)
        n.set_editor_property("parameter_name", name)
        n.set_editor_property("default_value", default)
        return n

    def world(self):
        return self.node(unreal.MaterialExpressionWorldPosition)

    def sample(self, tex, uv, normal=False):
        n = self.node(unreal.MaterialExpressionTextureSample)
        n.set_editor_property("texture", tex)
        n.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL if normal
                              else unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
        if normal:
            n.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
        mel.connect_material_expressions(uv, "", n, "UVs")
        return n

    def hlsl(self, code, out_type, **inputs):
        n = self.node(unreal.MaterialExpressionCustom)
        pins = []
        for key in inputs:
            pin = unreal.CustomInput()
            pin.set_editor_property("input_name", key)
            pins.append(pin)
        n.set_editor_property("inputs", pins)
        n.set_editor_property("code", code)
        n.set_editor_property("output_type", out_type)
        for key, src in inputs.items():
            mel.connect_material_expressions(src, "", n, key)
        return n

    def const(self, value, prop):
        c = self.node(unreal.MaterialExpressionConstant)
        c.set_editor_property("r", value)
        mel.connect_material_property(c, "", prop)

    def out(self, src, prop):
        mel.connect_material_property(src, "", prop)

    def save(self):
        mel.recompile_material(self.m)
        eal.save_asset(self.full)
        unreal.log("Created " + self.full)

F1 = unreal.CustomMaterialOutputType.CMOT_FLOAT1
F2 = unreal.CustomMaterialOutputType.CMOT_FLOAT2
F3 = unreal.CustomMaterialOutputType.CMOT_FLOAT3
P = unreal.MaterialProperty

# Pitch: two scales of blades, soft mottling, and worn earth at the goalmouths and centre spot.
m = Mat("M_Turf")
wp = m.world()
col = m.color(default=(0.1, 0.3, 0.1))
near = m.sample(T["grass"], m.hlsl("return P.xy / 260.0;", F2, P=wp))
far = m.sample(T["grass"], m.hlsl("return float2(P.y, P.x) / 1730.0;", F2, P=wp))
m.out(m.hlsl("""
float blades = 0.35 + Near * 1.3;
float mottle = 0.62 + Far * 0.76;
float3 grass = C * blades * mottle;
float2 a = (P.xy - float2(5000, 0)) / float2(330, 420);
float2 b = (P.xy + float2(5000, 0)) / float2(330, 420);
float2 c = P.xy / float2(420, 420);
float wear = exp(-dot(a, a)) + exp(-dot(b, b)) + 0.55 * exp(-dot(c, c));
wear = saturate(wear * ((Near.r + Far.r) * 2.4 - 1.7));
return lerp(grass, float3(0.13, 0.095, 0.045) * blades, wear * 0.55);
""", F3, C=col, Near=near, Far=far, P=wp), P.MP_BASE_COLOR)
m.out(m.sample(T["grassn"], m.hlsl("return P.xy / 260.0;", F2, P=wp), normal=True), P.MP_NORMAL)
m.const(0.88, P.MP_ROUGHNESS)
m.const(0.2, P.MP_SPECULAR)
m.save()

# Scrolling LED perimeter boards with an LED dot grid.
m = Mat("M_AdBoard")
wp = m.world()
col = m.color()
t = m.node(unreal.MaterialExpressionTime)
uv = m.hlsl("""
float u = abs(P.x) > 6150.0 ? P.y * sign(P.x) : -P.x * sign(P.y);
return float2(u / 1488.0 + T * 0.035, (99.0 - P.z) / 93.0);
""", F2, P=wp, T=t)
txt = m.sample(T["ads"], uv)
lit = m.hlsl("""
float u = abs(P.x) > 6150.0 ? P.y : P.x;
float2 cell = frac(float2(u, P.z) / 4.0) - 0.5;
float led = 0.55 + 0.9 * saturate(1.0 - dot(cell, cell) * 4.0);
return lerp(C * 0.45, float3(1.6, 1.6, 1.6), Tx) * led;
""", F3, C=col, Tx=txt, P=wp)
m.out(lit, P.MP_EMISSIVE_COLOR)
m.out(m.hlsl("return C * 0.05;", F3, C=col), P.MP_BASE_COLOR)
m.const(0.35, P.MP_ROUGHNESS)
m.save()

# Stands, walls and roof: world-projected concrete.
m = Mat("M_Concrete")
wp = m.world()
col = m.color()
a = m.sample(T["concrete"], m.hlsl("return float2(P.x + P.y, P.z) / 520.0;", F2, P=wp))
b = m.sample(T["concrete"], m.hlsl("return P.xy / 610.0;", F2, P=wp))
m.out(m.hlsl("return C * (0.25 + (A + B) * 0.75);", F3, C=col, A=a, B=b), P.MP_BASE_COLOR)
m.const(0.82, P.MP_ROUGHNESS)
m.save()

# Spectators: each one sways on its own phase and jumps when Excite is raised.
m = Mat("M_Crowd")
col = m.color()
excite = m.scalar("Excite", 0.0)
rand = m.node(unreal.MaterialExpressionPerInstanceRandom)
t = m.node(unreal.MaterialExpressionTime)
m.out(col, P.MP_BASE_COLOR)
m.out(m.hlsl("""
float sway = sin(T * (1.3 + R) + R * 40.0) * 2.5;
float jump = abs(sin(T * (6.0 + R * 3.0) + R * 6.28)) * E * (18.0 + R * 20.0);
return float3(sway, 0.0, jump);
""", F3, T=t, R=rand, E=excite), P.MP_WORLD_POSITION_OFFSET)
m.out(m.hlsl("return C * (0.04 + E * 0.12);", F3, C=col, E=excite), P.MP_EMISSIVE_COLOR)
m.const(0.9, P.MP_ROUGHNESS)
m.save()
