# Builds /Game/Touchline/M_Turf: a matte grass shader with a "Color" tint,
# broad mowing blotches and fine blade speckle. Run with -run=pythonscript.
import unreal

PATH, NAME = "/Game/Touchline", "M_Turf"
full = PATH + "/" + NAME
mel = unreal.MaterialEditingLibrary

if not unreal.EditorAssetLibrary.does_asset_exist(full):
    mat = unreal.AssetToolsHelpers.get_asset_tools().create_asset(NAME, PATH, unreal.Material, unreal.MaterialFactoryNew())

    def node(cls, x, y):
        return mel.create_material_expression(mat, cls, x, y)

    def noise(scale, lo, hi, y):
        n = node(unreal.MaterialExpressionNoise, -700, y)
        n.set_editor_property("scale", scale)
        n.set_editor_property("output_min", lo)
        n.set_editor_property("output_max", hi)
        n.set_editor_property("levels", 3)
        n.set_editor_property("quality", 1)
        n.set_editor_property("noise_function", unreal.NoiseFunction.NOISEFUNCTION_SIMPLEX_TEX)
        pos = node(unreal.MaterialExpressionWorldPosition, -900, y)
        mel.connect_material_expressions(pos, "", n, "Position")
        return n

    def multiply(a, b, x, y):
        m = node(unreal.MaterialExpressionMultiply, x, y)
        mel.connect_material_expressions(a, "", m, "A")
        mel.connect_material_expressions(b, "", m, "B")
        return m

    color = node(unreal.MaterialExpressionVectorParameter, -700, -250)
    color.set_editor_property("parameter_name", "Color")
    color.set_editor_property("default_value", unreal.LinearColor(0.07, 0.22, 0.05, 1.0))

    broad = noise(0.0025, 0.82, 1.15, 0)     # patches a few metres wide
    fine = noise(0.11, 0.70, 1.30, 250)      # blade-sized speckle
    shade = multiply(broad, fine, -400, 100)
    base = multiply(color, shade, -200, -100)
    mel.connect_material_property(base, "", unreal.MaterialProperty.MP_BASE_COLOR)

    for value, prop, y in ((0.92, unreal.MaterialProperty.MP_ROUGHNESS, 400),
                           (0.15, unreal.MaterialProperty.MP_SPECULAR, 500)):
        c = node(unreal.MaterialExpressionConstant, -200, y)
        c.set_editor_property("r", value)
        mel.connect_material_property(c, "", prop)

    mat.set_editor_property("used_with_instanced_static_meshes", True)
    mel.recompile_material(mat)
    unreal.EditorAssetLibrary.save_asset(full)
    unreal.log("Created " + full)
else:
    unreal.log(full + " already exists")
