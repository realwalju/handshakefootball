"""The footballers' materials. Runs in the editor's Python."""
import unreal
from . import layout

mel = unreal.MaterialEditingLibrary
library = unreal.EditorAssetLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()
F1, F2, F3 = (getattr(unreal.CustomMaterialOutputType, "CMOT_FLOAT%d" % n) for n in (1, 2, 3))
P = unreal.MaterialProperty


class Graph:
    """A material under construction."""

    def __init__(self, folder, name, shading, skeletal=True):
        self.path, self.count = folder + "/" + name, 0
        if library.does_asset_exist(self.path):
            library.delete_asset(self.path)
        self.material = tools.create_asset(name, folder, unreal.Material, unreal.MaterialFactoryNew())
        self.material.set_editor_property("shading_model", shading)
        self.material.set_editor_property("used_with_skeletal_mesh", skeletal)

    def node(self, cls, **properties):
        self.count += 1
        n = mel.create_material_expression(self.material, cls, -300 * (1 + self.count % 5), 90 * self.count)
        for key, value in properties.items():
            n.set_editor_property(key, value)
        return n

    def color(self, name, value):
        return self.node(unreal.MaterialExpressionVectorParameter, parameter_name=name, default_value=unreal.LinearColor(*value, 1.0) if len(value) == 3 else unreal.LinearColor(*value))

    def scalar(self, name, value):
        return self.node(unreal.MaterialExpressionScalarParameter, parameter_name=name, default_value=value)

    def uv(self, times=1.0, channel=0):
        return self.node(unreal.MaterialExpressionTextureCoordinate, u_tiling=times, v_tiling=times, coordinate_index=channel)

    def sample(self, texture, uv, kind="LINEAR_COLOR", name=None):
        """Reads a texture, one that instances can replace if it gets a name."""
        cls, more = (unreal.MaterialExpressionTextureSampleParameter2D, {"parameter_name": name}) if name else (unreal.MaterialExpressionTextureSample, {})
        n = self.node(cls, texture=texture, sampler_type=getattr(unreal.MaterialSamplerType, "SAMPLERTYPE_" + kind),
                      sampler_source=unreal.SamplerSourceMode.SSM_WRAP_WORLD_GROUP_SETTINGS, **more)
        self.link(uv, n, "UVs")
        return n

    def sheet(self, texture, kind="LINEAR_COLOR"):
        return self.node(unreal.MaterialExpressionTextureObject, texture=texture, sampler_type=getattr(unreal.MaterialSamplerType, "SAMPLERTYPE_" + kind))

    def link(self, source, target, pin="", output=""):
        mel.connect_material_expressions(source, output, target, pin)

    def minus(self, a, b):
        n = self.node(unreal.MaterialExpressionSubtract)
        self.link(a, n, "A")
        self.link(b, n, "B")
        return n

    def code(self, text, kind, extra=(), **inputs):
        """A piece of HLSL. extra names further float outputs; an input is a node or a (node, output) pair."""
        n = self.node(unreal.MaterialExpressionCustom, code=text, output_type=kind)
        pins = []
        for key in inputs:
            pin = unreal.CustomInput()
            pin.set_editor_property("input_name", key)
            pins.append(pin)
        n.set_editor_property("inputs", pins)
        outputs = []
        for key in extra:
            out = unreal.CustomOutput()
            out.set_editor_property("output_name", key)
            out.set_editor_property("output_type", F1)
            outputs.append(out)
        n.set_editor_property("additional_outputs", outputs)
        for key, source in inputs.items():
            source, pin = source if isinstance(source, tuple) else (source, "")
            self.link(source, n, key, pin)
        return n

    def out(self, source, prop, pin=""):
        mel.connect_material_property(source, pin, prop)

    def save(self):
        mel.recompile_material(self.material)
        library.save_asset(self.path)


def box_test(panel):
    left, top, right, bottom = layout.BOX[panel]
    return "(p.x > %g && p.x < %g && p.y > %g && p.y < %g)" % (left, right, top, bottom)


def place(panel):
    return "float2(%g, %g)" % layout.PLACE[panel]


KIT = """
struct Prints
{
	Texture2D Sheet; SamplerState Smp; float2 Dx, Dy;
	// Ink coverage of one cell of the glyph sheet, for a place q in it (-0.5 to 0.5) and its size in cm.
	float Cell(float Code, float2 q, float Size)
	{
		if (any(abs(q) > 0.49)) return 0;
		float2 At = (float2(fmod(Code, CELLS), floor(Code / CELLS)) + 0.5 + q) / CELLS;
		float Pixel = max(length(Dx), length(Dy)) / Size;
		float D = Sheet.SampleGrad(Smp, At, Dx / Size / CELLS, Dy / Size / CELLS).r;
		return saturate(0.5 + (D - 0.5) * 2 * SPREAD / max(Pixel, 1e-4));
	}
	float Number(float Value, float2 q, float High)
	{
		if (Value < 0) return 0;
		float Size = High / 0.72, Wide = High * 0.55;
		float Tens = floor(Value / 10), Ones = Value - Tens * 10;
		q.x *= 1.22;
		if (Tens < 1) return Cell(DIGIT + Ones, q / Size, Size);
		Wide *= Tens == 1 ? 0.9 : 1.0;
		return max(Cell(DIGIT + Tens, float2(q.x + Wide * 0.61, q.y) / Size, Size), Cell(DIGIT + Ones, float2(q.x - Wide * 0.61, q.y) / Size, Size));
	}
} Ink;
float2 p = UV * ATLAS;
Ink.Sheet = Glyphs; Ink.Smp = GlyphsSampler; Ink.Dx = ddx(p); Ink.Dy = ddy(p);
float Pixel = max(length(Ink.Dx), length(Ink.Dy)) + 1e-4;
float Trimmed = Mask.g;
float3 Color = Trim;
Print = 0;
Hard = 0;
Wet = 0;
bool Front = FRONT, Back = BACK;
if (Front || Back)
{
	float2 q = p - (Front ? AT_FRONT : AT_BACK);
	float Stripes = saturate((abs(frac(q.x / 9.4 + 0.5) - 0.5) * 9.4 - 2.35) / Pixel + 0.5);
	float Bars = saturate(((q.y - 8) / 62 - frac(q.y / 2.6)) * 2.6 / Pixel + 0.5);
	float Slashes = saturate((abs(frac((q.y + abs(q.x) * 0.8) / 14) - 0.5) * 14 - 3.4) / Pixel + 0.5);
	float Mark = Style < 0.5 ? Stripes : Style < 1.5 ? Bars : Slashes;
	Color = lerp(Shirt, Pattern, Mark);
	if (Back)
	{
		Print = Ink.Number(Number, q - float2(0, 33), 24);
		float2 n = q - float2(0, 15.2);
		if (abs(n.y) < 4.2)
		{
			float S[12] = { Edge0.x, Edge0.y, Edge0.z, Edge0.w, Edge1.x, Edge1.y, Edge1.z, Edge1.w, Edge2.x, Edge2.y, Edge2.z, Edge2.w };
			float L[12] = { Name0.x, Name0.y, Name0.z, Name0.w, Name1.x, Name1.y, Name1.z, Name1.w, Name2.x, Name2.y, Name2.z, Name2.w };
			for (int k = 0; k < 11; ++k)
			{
				if (n.x >= S[k] && n.x < S[k + 1])
				{
					Print = Ink.Cell(L[k], float2((n.x - 0.5 * (S[k] + S[k + 1])) / Squeeze, n.y) / 8.3, 8.3);
				}
			}
		}
	}
	else
	{
		Print = Ink.Number(Number, q - float2(-8.6, 22), 7.5);
		float2 b = (q - float2(8.6, 21.5)) / 9.5;
		float Shield = Ink.Cell(Crest, b, 9.5), Inner = Ink.Cell(Crest, b * 1.16, 8.2);
		Color = lerp(Color, lerp(Trim, Badge, Inner), Shield);
		Color = lerp(Color, Trim, Ink.Cell(Crest + 1, b, 9.5));
	}
	Color = lerp(Color, PrintColor, Print);
	Color = lerp(Color, Trim, Trimmed);
	// Sweat soaks the chest or the spine first, then the sides under the arms.
	float2 s = (q - float2(0, Front ? 24 : 30)) / (Front ? float2(11, 13) : float2(9, 22)), a = (float2(abs(q.x), q.y) - float2(25, 28)) / float2(7, 14);
	Wet = Sweat * smoothstep(0.30, 0.62, max(exp(-dot(s, s)), exp(-dot(a, a))) * (0.55 + 0.6 * Blotch) * (0.4 + 0.6 * Sweat) + 0.1 * Sweat);
	Color *= 1 - 0.34 * Wet;
}
else if (p.y < 68)
{
	Color = lerp(Sleeve, Trim, Trimmed);
}
else if (p.y < 114)
{
	bool Left = p.x < 73;
	float2 q = p - (Left ? AT_SHORTS_L : AT_SHORTS_R);
	float Side = saturate((1.7 - abs(q.x)) / Pixel + 0.5);
	Color = lerp(Shorts, ShortsTrim, Side);
	if (Left)
	{
		Print = Ink.Number(Number, q - float2(-15.5, -66.5), 7.5);
		Color = lerp(Color, ShortsTrim, Print);
	}
}
else if (p.x < 77.5 && p.y < 162)
{
	float v = p.y - AT_SOCK.y + 46.4;
	float Hoop = saturate((0.55 - abs(abs(v - 7.6) - 1.0)) / Pixel + 0.5);
	Color = lerp(Sock, SockTrim, max(Trimmed, Hoop));
}
else if (p.x < 139.5 && p.y < 162)
{
	Hard = 1;
	Color = lerp(lerp(Boot, BootTrim, Trimmed), Sole, Mask.b);
}
else if (p.y < 162)
{
	Color = lerp(Glove, GloveTrim, Trimmed);
	Hard = 0.5;
}
return Color * lerp(0.82, 1.0, Mask.r);
"""


# Loose cloth in the wind of running: it fills behind the body and ripples. At and Out are in the pose the model was made in.
FLUTTER = """
float2 p = UV * ATLAS;
float Loose = p.y < 68 ? max(smoothstep(120, 92, At.z) * step(abs(At.x), 24), 0.6 * smoothstep(24, 38, abs(At.x))) : p.y < 114 ? 0.6 * smoothstep(82, 62, At.z) : 0;
float Ripple = sin(dot(At, float3(0.17, 0.12, 0.24)) + Time * 13) + 0.6 * sin(dot(At, float3(-0.26, 0.10, 0.15)) + Time * 21.7);
return Normal * Loose * Air * (0.45 + 0.38 * Ripple + 1.5 * saturate(-Out.y));
"""


def kit(folder, textures):
    g = Graph(folder, "M_Kit", unreal.MaterialShadingModel.MSM_CLOTH)
    g.material.set_editor_property("two_sided", True)
    uv = g.uv()
    mask = g.sample(textures["T_Kit_M"], uv, "MASKS", "Marks")
    code = KIT
    for key, value in {"CELLS": "8.0", "SPREAD": "%g" % layout.SPREAD, "DIGIT": "%g" % layout.GLYPHS.index("0"), "ATLAS": "%g" % layout.ATLAS,
                       "FRONT": box_test(layout.SHIRT_FRONT), "BACK": box_test(layout.SHIRT_BACK)}.items():
        code = code.replace("= " + key, "= " + value).replace("/ " + key, "/ " + value).replace("* " + key, "* " + value).replace("(" + key, "(" + value).replace(", " + key, ", " + value)
    for key, panel in (("AT_FRONT", layout.SHIRT_FRONT), ("AT_BACK", layout.SHIRT_BACK), ("AT_SHORTS_L", layout.SHORTS_L), ("AT_SHORTS_R", layout.SHORTS_R), ("AT_SOCK", layout.SOCK_L)):
        code = code.replace(key, place(panel))
    colors = {"Shirt": (0.62, 0.05, 0.035), "Pattern": (0.5, 0.035, 0.028), "Sleeve": (0.62, 0.05, 0.035), "Trim": (0.72, 0.72, 0.7), "PrintColor": (0.75, 0.75, 0.73),
              "Badge": (0.3, 0.02, 0.02), "Shorts": (0.72, 0.72, 0.7), "ShortsTrim": (0.62, 0.05, 0.035), "Sock": (0.62, 0.05, 0.035), "SockTrim": (0.72, 0.72, 0.7),
              "Boot": (0.02, 0.02, 0.022), "BootTrim": (0.7, 0.7, 0.7), "Sole": (0.1, 0.1, 0.1), "Glove": (0.7, 0.7, 0.68), "GloveTrim": (0.03, 0.03, 0.03),
              "Name0": (0, 0, 0, 0), "Name1": (0, 0, 0, 0), "Name2": (0, 0, 0, 0), "Edge0": (99, 99, 99, 99), "Edge1": (99, 99, 99, 99), "Edge2": (99, 99, 99, 99)}
    scalars = {"Number": 10, "Sweat": 0, "Style": 0, "Crest": layout.CREST_CORAL, "Squeeze": 1}
    inputs = {k: (g.color(k, v), "RGBA" if len(v) == 4 else "") for k, v in colors.items()}
    inputs.update({k: g.scalar(k, v) for k, v in scalars.items()})
    paint = g.code(code, F3, ("Print", "Hard", "Wet"), Blotch=(g.sample(textures["T_Hair"], g.uv(5.0)), "B"), UV=uv, Mask=(mask, "RGB"), Glyphs=g.sheet(textures["T_Glyphs"]), **inputs)
    g.out(paint, P.MP_BASE_COLOR)
    weave = g.sample(textures["T_Weave"], g.uv(layout.ATLAS / 2.56), "MASKS")
    hard, ink = (paint, "Hard"), (paint, "Print")
    g.out(g.code("return lerp(lerp(lerp(0.74, 0.5, Wet), 0.45, Ink), 0.38, Hard * 0.9);", F1, Wet=(paint, "Wet"), Ink=ink, Hard=hard), P.MP_ROUGHNESS)
    g.out(g.code("return lerp(0.35, 0.5, max(Ink, Hard));", F1, Ink=ink, Hard=hard), P.MP_SPECULAR)
    g.out(g.code("return (1 - Hard) * (1 - Ink) * 0.7;", F1, Ink=ink, Hard=hard), P.MP_CUSTOM_DATA0)
    g.out(g.code("return C * 0.6 + dot(C, 0.333) * 0.25 + 0.02;", F3, C=paint), P.MP_SUBSURFACE_COLOR)
    g.out(g.code("""
float3 Fine = float3((Weave.xy * 2 - 1) * 0.55 * (1 - Hard) * (1 - 0.7 * Ink), 1);
return normalize(float3(Folds.xy + Fine.xy, Folds.z));
""", F3, Folds=g.sample(textures["T_Kit_N"], uv, "NORMAL", "Folds"), Weave=(weave, "RGB"), Hard=hard, Ink=ink), P.MP_NORMAL)
    g.out(mask, P.MP_AMBIENT_OCCLUSION, "R")
    air = g.node(unreal.MaterialExpressionScalarParameter, parameter_name="Airflow", use_custom_primitive_data=True, primitive_data_index=2)
    g.out(g.code(FLUTTER.replace("ATLAS", "%g" % layout.ATLAS), F3, UV=uv, At=g.node(unreal.MaterialExpressionPreSkinnedPosition), Out=g.node(unreal.MaterialExpressionPreSkinnedNormal),
                 Normal=g.node(unreal.MaterialExpressionVertexNormalWS), Time=g.node(unreal.MaterialExpressionTime), Air=air), P.MP_WORLD_POSITION_OFFSET)
    g.save()


SKIN = """
bool Head = UV.x < 0.5;
float Edge = (Face.r - 0.5) * 8, Angle = Face.b * 90, Grain = Strand.r;
Edge -= Recede * smoothstep(75, 20, Angle) * (1 + 0.6 * exp(-pow((Angle - 38) / 14, 2)));
float Shaved = smoothstep(-0.35, 0.8, Edge + (Grain - 0.5) * 0.6) * Scalp;
float Beard = smoothstep(-0.5, 0.9, min((Face.g - 0.5) * 8, (Reach + 10 - Angle) * 0.12) + (Grain - 0.5) * 0.5) * Stubble * lerp(0.45, 0.8, Grain);
Ink = Head ? max(max(Shaved, Beard), Face.a * Brow) * 0.94 : 0;

float3 Color = Tone * lerp(1, Detail * 2, 0.75);
float2 q = float2(abs(UV.x * 2 - 0.5), UV.y);
float Warm = Head ? saturate(0.7 * exp(-dot(q - float2(0.205, 0.51), q - float2(0.205, 0.51)) * 130) + 0.8 * exp(-dot(q - float2(0, 0.49), q - float2(0, 0.49)) * 500) + 0.7 * smoothstep(0.34, 0.36, q.x) * smoothstep(0.6, 0.55, q.y) * smoothstep(0.34, 0.38, q.y)) : 0;
Color *= lerp(1, float3(1.04, 0.78, 0.74), Warm * saturate(Tone.r * 1.8 - 0.1));
Color = lerp(Color, Tone * float3(0.98, 0.60, 0.58) + float3(0.012, 0, 0.002), Marks.b * 0.8);
float Spot = smoothstep(0.80, 0.90, Strand.g) * smoothstep(0.45, 0.8, Grain) * smoothstep(0.34, 0.1, q.x) * smoothstep(0.62, 0.5, q.y) * smoothstep(0.2, 0.35, q.y);
Color *= lerp(1, float3(0.72, 0.58, 0.48), Head ? Spot * Freckles : 0);

float Wet = Sweat * saturate(0.45 + (Strand.b - 0.6) * 2.2) * (1 - 0.6 * Ink);
Rough = lerp(lerp(Marks.g, 0.5, 0.25), 0.20, Wet * 0.85);
Shine = lerp(0.35 * Marks.r, 0.6, Wet);
return lerp(Color, HairColor * 1.15, Ink) * lerp(1, 0.86, Wet);
"""


def skin(folder, textures):
    """Skin of any tone, with shaved hair, stubble and brows painted on, and sweat. The head fills the left half of its textures."""
    profile = folder + "/SP_Skin"
    if not library.does_asset_exist(profile):
        tools.create_asset("SP_Skin", folder, unreal.SubsurfaceProfile, unreal.SubsurfaceProfileFactory())
    asset = unreal.load_asset(profile)
    settings = asset.get_editor_property("settings")
    settings.set_editor_property("enable_burley", False)  # its random samples show as coloured grain on moving players
    settings.set_editor_property("scatter_radius", 0.8)
    asset.set_editor_property("settings", settings)
    library.save_asset(profile)
    g = Graph(folder, "M_Skin", unreal.MaterialShadingModel.MSM_SUBSURFACE_PROFILE)
    g.material.set_editor_property("subsurface_profile", asset)
    uv = g.uv()
    head_uv = g.code("return UV * float2(2, 1);", F2, UV=uv)
    strand = g.sample(textures["T_Hair"], g.code("return UV * float2(11, 5.5);", F2, UV=uv))
    face = g.sample(textures["T_Face"], head_uv)
    marks = g.sample(textures["T_Skin_M"], uv, "MASKS")
    inputs = {"Tone": g.color("Tone", (0.3, 0.17, 0.11)), "HairColor": g.color("HairColor", (0.02, 0.014, 0.01))}
    inputs.update({k: g.scalar(k, v) for k, v in {"Scalp": 0.9, "Stubble": 0, "Reach": 90, "Brow": 0.9, "Recede": 0, "Freckles": 0, "Sweat": 0}.items()})
    paint = g.code(SKIN, F3, ("Ink", "Rough", "Shine"), UV=uv, Detail=(g.sample(textures["T_Skin_D"], uv, "COLOR"), "RGB"), Face=(face, "RGBA"), Strand=(strand, "RGB"), Marks=(marks, "RGB"), **inputs)
    g.out(paint, P.MP_BASE_COLOR)
    g.out(paint, P.MP_ROUGHNESS, "Rough")
    g.out(paint, P.MP_SPECULAR, "Shine")
    g.out(g.code("return 1 - 0.8 * Ink;", F1, Ink=(paint, "Ink")), P.MP_OPACITY)
    pores = g.sample(textures["T_SkinMicroNormal"], g.code("return UV * (UV.x < 0.5 ? float2(26, 13) : float2(70, 35));", F2, UV=uv), "NORMAL")
    g.out(g.code("return normalize(float3(Shape.xy + Pores.xy * 0.5, Shape.z));", F3, Shape=g.sample(textures["T_Skin_N"], uv, "NORMAL"), Pores=pores), P.MP_NORMAL)
    g.save()


def eye(folder, textures):
    """A wet eyeball, darker under the upper lid and in the corners."""
    g = Graph(folder, "M_Eye", unreal.MaterialShadingModel.MSM_DEFAULT_LIT)
    uv = g.uv()
    turn = g.node(unreal.MaterialExpressionVectorParameter, parameter_name="EyeTurn", use_custom_primitive_data=True, primitive_data_index=0)
    picture = g.sample(textures["T_Eye"], g.code("return UV + float2(-Turn.x, Turn.y) * 0.36;", F2, UV=uv, Turn=(turn, "RGB")), "COLOR")
    paint = g.code("""
float2 q = UV - 0.5;
float Shade = lerp(0.35, 1, smoothstep(-0.16, 0.0, q.y)) * lerp(0.5, 1, smoothstep(0.34, 0.18, abs(q.x)));
// A blink: skin with a dark lower edge comes down over the eye for a fifth of a second.
float Every = 2.6 + 2.2 * Phase, Shut = saturate(1.6 - abs(frac(Time / Every + Phase) * Every - 0.12) / 0.07);
float Lid = q.y - lerp(-0.30, 0.19, Shut) + q.x * q.x * 0.5;
Skin = smoothstep(0.01, -0.01, Lid);
return lerp(Picture.rgb * lerp(1, Iris * 2.6, Picture.a) * Shade, Tone * float3(0.80, 0.70, 0.68) * lerp(1, 0.12, smoothstep(-0.05, -0.01, Lid)), Skin);
""", F3, ("Skin",), UV=uv, Picture=(picture, "RGBA"), Iris=g.color("Iris", (0.1, 0.05, 0.02)), Tone=g.color("Tone", (0.3, 0.17, 0.11)),
                   Phase=g.scalar("Phase", 0), Time=g.node(unreal.MaterialExpressionTime))
    g.out(paint, P.MP_BASE_COLOR)
    g.out(g.code("return lerp(0.07, 0.5, Skin);", F1, Skin=(paint, "Skin")), P.MP_ROUGHNESS)
    g.save()


HAIR = """
float Up = Extra.x, Dense = Extra.y;
float Tall = Strand.r * lerp(0.45, 1, Lock) * 1.25;
Show = Dense > 2.5 ? Strand.a * 1.6 : Dense > 1.5 ? 1 : 0.5 + Tall - Up - (1 - Dense) * 0.9 + (InterleavedGradientNoise(Parameters.SvPosition.xy, View.StateFrameIndexMod8) - 0.5) * 0.15;  // the noise averages out to soft edges
Deep = Up;
return lerp(HairColor, TipColor, Up * Up) * lerp(0.35, 1.1, Up) * lerp(0.55, 1.35, Strand.g) * lerp(0.55, 1.15, Lock);
"""


def hair(folder, textures):
    """Shells of hair: see hair.py for what the second texture channel holds."""
    g = Graph(folder, "M_Hair", unreal.MaterialShadingModel.MSM_DEFAULT_LIT)
    g.material.set_editor_property("blend_mode", unreal.BlendMode.BLEND_MASKED)
    g.material.set_editor_property("opacity_mask_clip_value", 0.5)
    strand, lock = g.sample(textures["T_Hair"], g.uv()), g.sample(textures["T_Hair"], g.uv(0.37))
    paint = g.code(HAIR, F3, ("Show", "Deep"), Strand=(strand, "RGBA"), Lock=(lock, "B"), Extra=g.uv(channel=1),
                   HairColor=g.color("HairColor", (0.02, 0.014, 0.01)), TipColor=g.color("TipColor", (0.02, 0.014, 0.01)))
    g.out(paint, P.MP_BASE_COLOR)
    g.out(paint, P.MP_OPACITY_MASK, "Show")
    g.out(g.code("return lerp(0.35, 1, Up);", F1, Up=(paint, "Deep")), P.MP_AMBIENT_OCCLUSION)
    g.out(g.scalar("Roughness", 0.55), P.MP_ROUGHNESS)
    g.out(g.code("return 0.3 * Up;", F1, Up=(paint, "Deep")), P.MP_SPECULAR)
    g.out(g.code("return normalize(float3((Strand.g - 0.5) * 0.8, (Lock - 0.75) * 1.2, 1));", F3, Strand=(strand, "RGB"), Lock=(lock, "B")), P.MP_NORMAL)
    g.save()


def instance(folder, name, parent, looks, textures=()):
    """A material with its own colours and numbers. Returns it."""
    path = folder + "/" + name
    if library.does_asset_exist(path):
        library.delete_asset(path)
    made = tools.create_asset(name, folder, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
    mel.set_material_instance_parent(made, unreal.load_asset(folder + "/" + parent))
    for key, value in looks.items():
        if isinstance(value, list):
            mel.set_material_instance_vector_parameter_value(made, key, unreal.LinearColor(*value, 1.0))
        else:
            mel.set_material_instance_scalar_parameter_value(made, key, value)
    for key, value in dict(textures).items():
        mel.set_material_instance_texture_parameter_value(made, key, value)
    library.save_asset(path)


def build(folder, textures, people):
    """The four materials, and one instance of each per player where players differ."""
    for make in (kit, skin, eye, hair):
        make(folder, textures)
    instance(folder, "MI_KitLong", "M_Kit", {}, {"Folds": textures["T_KitLong_N"], "Marks": textures["T_KitLong_M"]})
    for number, looks in people.items():
        for slot in ("Skin", "Eye", "Hair"):
            instance(folder, "MI_%s_%s" % (slot, number), "M_" + slot, looks[slot])


def of_player(folder, number, looks):
    """The materials that a player's mesh wears, by slot."""
    out = {slot: unreal.load_asset("%s/MI_%s_%s" % (folder, slot, number)) for slot in ("Skin", "Eye", "Hair")}
    out["Kit"] = unreal.load_asset(folder + ("/MI_KitLong" if looks["Kit"]["Keeper"] else "/M_Kit"))
    return out
