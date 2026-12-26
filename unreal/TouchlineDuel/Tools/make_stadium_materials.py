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
    "concrete": texture("T_Concrete"),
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

# Walkways and tower bases: world-projected concrete.
m = Mat("M_Concrete")
wp = m.world()
col = m.color()
a = m.sample(T["concrete"], m.hlsl("return float2(P.x + P.y, P.z) / 520.0;", F2, P=wp))
b = m.sample(T["concrete"], m.hlsl("return P.xy / 610.0;", F2, P=wp))
m.out(m.hlsl("return C * (0.25 + (A + B) * 0.75);", F3, C=col, A=a, B=b), P.MP_BASE_COLOR)
m.const(0.82, P.MP_ROUGHNESS)
m.save()
