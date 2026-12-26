# Builds the materials of the lighting rig in /Game/Touchline from scratch.
# Run with: python Tools/td.py script Tools/make_light_materials.py --rendering
import unreal

PATH = "/Game/Touchline"
mel = unreal.MaterialEditingLibrary
eal = unreal.EditorAssetLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()
P = unreal.MaterialProperty
F1 = unreal.CustomMaterialOutputType.CMOT_FLOAT1
F3 = unreal.CustomMaterialOutputType.CMOT_FLOAT3


class Mat:
    """A material made of one or two short HLSL snippets and their inputs."""

    def __init__(self, name, **settings):
        self.path = PATH + "/" + name
        if eal.does_asset_exist(self.path):
            eal.delete_asset(self.path)
        self.asset = tools.create_asset(name, PATH, unreal.Material, unreal.MaterialFactoryNew())
        for key, value in settings.items():
            self.asset.set_editor_property(key, value)
        self.y = 0

    def node(self, cls, **settings):
        self.y += 120
        n = mel.create_material_expression(self.asset, cls, -700, self.y)
        for key, value in settings.items():
            n.set_editor_property(key, value)
        return n

    def scalar(self, name, default):
        return self.node(unreal.MaterialExpressionScalarParameter, parameter_name=name, default_value=default)

    def color(self, name, *rgb):
        return self.node(unreal.MaterialExpressionVectorParameter, parameter_name=name, default_value=unreal.LinearColor(*rgb, 1.0))

    def hlsl(self, code, output, **inputs):
        pins = []
        for key in inputs:
            pin = unreal.CustomInput()
            pin.set_editor_property("input_name", key)
            pins.append(pin)
        n = self.node(unreal.MaterialExpressionCustom, inputs=pins, code=code, output_type=output)
        for key, source in inputs.items():
            mel.connect_material_expressions(source, "", n, key)
        return n

    def const(self, value, prop):
        mel.connect_material_property(self.node(unreal.MaterialExpressionConstant, r=value), "", prop)

    def out(self, source, prop):
        mel.connect_material_property(source, "", prop)

    def save(self):
        mel.recompile_material(self.asset)
        eal.save_asset(self.path)
        unreal.log("Created " + self.path)


# Front glass of a floodlight: brightest when looked at along the beam, dark glass when switched off.
m = Mat("M_Lamp", used_with_instanced_static_meshes=True)
facing = m.node(unreal.MaterialExpressionFresnel, exponent=1.0, base_reflect_fraction=0.0)
m.out(m.hlsl("""
float r = length(P.xy) / 50.0;  // a small burning middle in a wide mirror
float lens = 0.10 + 0.25 * smoothstep(1.0, 0.75, r) + 2.4 * exp(-r * r * 9.0);
return Tint * Glow * lens * lerp(0.12, 1.0, pow(saturate(1.0 - Edge), 1.5));
""", F3, P=m.node(unreal.MaterialExpressionLocalPosition, local_origin=unreal.LocalPositionOrigin.INSTANCE),
             Tint=m.color("Tint", 1.0, 0.98, 0.95), Glow=m.scalar("Glow", 0.0), Edge=facing), P.MP_EMISSIVE_COLOR)
m.const(0.25, P.MP_BASE_COLOR)
m.const(0.15, P.MP_ROUGHNESS)
m.save()

# Beam pattern of one bank of floodlights. Its lamps are aimed all over the pitch, most of them at the far side, so
# the light is even; beyond the pitch it falls away quickly and the crowd sits in the dark.
m = Mat("M_FloodBeam", material_domain=unreal.MaterialDomain.MD_LIGHT_FUNCTION, force_compatible_with_light_function_atlas=True)
m.out(m.hlsl("""
float2 q = (UV.yx - 0.5) * 2.0 * Tan;
float3 ray = normalize(Forward + Right * q.x + Up * q.y);
float reach = At.z / max(-ray.z, 0.0005);
float2 past = max(abs(At.xy + ray.xy * reach) - float2(5650.0, 3800.0), 0.0);
float edge = smoothstep(1.0, 0.0, length(past) / 1600.0);
return lerp(Spill, 1.0, edge) * saturate(reach / 13500.0);
""", F1, UV=m.node(unreal.MaterialExpressionTextureCoordinate), At=m.color("At", 0, 0, 1), Forward=m.color("Forward", 1, 0, 0),
             Right=m.color("Right", 0, 1, 0), Up=m.color("Up", 0, 0, 1), Tan=m.scalar("Tan", 1.0), Spill=m.scalar("Spill", 0.15)),
      P.MP_EMISSIVE_COLOR)
m.save()

# Glare round a bank of lit lamps, as a lens shows it: a soft halo with faint spikes, only when the lamps face the camera.
m = Mat("M_LampGlare", blend_mode=unreal.BlendMode.BLEND_ADDITIVE, shading_model=unreal.MaterialShadingModel.MSM_UNLIT,
        disable_depth_test=True)
m.out(m.hlsl("""
float2 p = (UV - 0.5) * 2.0;
float r = length(p);
float angle = atan2(p.y, p.x);
float halo = pow(1.0 + r * r * 90.0, -1.3);
float spikes = pow(abs(cos(angle * 4.0)), 80.0) * exp(-r * 7.0) * 0.35;
float facing = saturate(dot(normalize(Cam - Lamp), normalize(float3(0, 0, 0) - Lamp)));
float clear = saturate((Behind - Here + 900.0) / 900.0);
return Tint * Glow * (halo + spikes) * pow(saturate(1.0 - r), 1.5) * facing * facing * clear;
""", F3, UV=m.node(unreal.MaterialExpressionTextureCoordinate), Cam=m.node(unreal.MaterialExpressionCameraPositionWS),
             Lamp=m.node(unreal.MaterialExpressionObjectPositionWS), Behind=m.node(unreal.MaterialExpressionSceneDepth),
             Here=m.node(unreal.MaterialExpressionPixelDepth), Tint=m.color("Tint", 0.85, 0.93, 1.0), Glow=m.scalar("Glow", 1.0)),
      P.MP_EMISSIVE_COLOR)
m.save()

# Light that a player's boots, shins and body keep from the turf close by. Multiplies what is already drawn there.
# TouchlineMatchEffects.cpp fills in the ends of the limbs.
m = Mat("M_GroundShade", shading_model=unreal.MaterialShadingModel.MSM_UNLIT, blend_mode=unreal.BlendMode.BLEND_MODULATE,
        used_with_instanced_static_meshes=True, translucency_pass=unreal.MaterialTranslucencyPass.MTP_BEFORE_DOF)
m.asset.set_editor_property("use_translucency_vertex_fog", False)
limb = lambda index: m.node(unreal.MaterialExpressionPerInstanceCustomData3Vector, data_index=index * 3)
m.out(m.hlsl("""
struct FLimb
{
	// Share of the sky hidden by the nearest point of a rounded limb, seen from the turf.
	float Hides(float2 at, float3 a, float3 b, float radius)
	{
		float3 along = b - a, from = float3(at, 0.0) - a;
		float3 near = a + along * saturate(dot(from, along) / max(dot(along, along), 1.0));
		float height = max(near.z, radius);
		float far2 = dot(near.xy - at, near.xy - at) + height * height;
		return saturate(radius * radius * height / (far2 * sqrt(far2)));
	}
} Limb;
float2 at = W.xy;
float light = 1.0 - saturate(1.3 * Limb.Hides(at, AnkleL, ToeL, 7.5));
light *= 1.0 - saturate(1.3 * Limb.Hides(at, AnkleR, ToeR, 7.5));
light *= 1.0 - Limb.Hides(at, AnkleL, KneeL, 9.0);
light *= 1.0 - Limb.Hides(at, AnkleR, KneeR, 9.0);
light *= 1.0 - Limb.Hides(at, KneeL, Hips, 13.0);
light *= 1.0 - Limb.Hides(at, KneeR, Hips, 13.0);
light *= 1.0 - Limb.Hides(at, Hips, Neck, 22.0);
// From the gantry a player also needs a broad soft patch to stand on.
float2 middle = (AnkleL.xy + AnkleR.xy + Hips.xy) / 3.0 - at;
light *= 1.0 - 0.38 * exp(-dot(middle, middle) / 2100.0) * exp(-max(min(AnkleL.z, AnkleR.z) - 10.0, 0.0) / 60.0);
float2 edge = abs(UV - 0.5) * 2.0;
return lerp(1.0, max(light, 0.10), smoothstep(1.0, 0.7, length(edge)));
""", F1, W=m.node(unreal.MaterialExpressionWorldPosition), UV=m.node(unreal.MaterialExpressionTextureCoordinate),
             AnkleL=limb(0), ToeL=limb(1), AnkleR=limb(2), ToeR=limb(3), KneeL=limb(4), KneeR=limb(5), Hips=limb(6), Neck=limb(7)),
      P.MP_EMISSIVE_COLOR)
m.save()

# A soft puff on a card that faces the camera: breath when Drops is 0, water thrown up from the turf when it is 1.
m = Mat("M_Puff", blend_mode=unreal.BlendMode.BLEND_TRANSLUCENT, shading_model=unreal.MaterialShadingModel.MSM_UNLIT,
        two_sided=True, used_with_instanced_static_meshes=True)
own = lambda index: m.node(unreal.MaterialExpressionPerInstanceCustomData, data_index=index, const_default_value=0.0)
m.out(m.color("Light", 1.0, 1.0, 1.0), P.MP_EMISSIVE_COLOR)
m.out(m.hlsl("""
float2 p = (UV - 0.5) * 2.0;
float blob = saturate(1.0 - dot(p, p));
float2 grid = UV * 22.0;
float2 cell = floor(grid);
float3 r = frac(sin(float3(dot(cell, float2(12.99, 78.23)), dot(cell, float2(39.35, 11.14)), dot(cell, float2(73.16, 52.24))) + Seed * 6.28) * 43758.55);
float drop = smoothstep(0.24, 0.10, length(frac(grid) - 0.25 - 0.5 * r.xy)) * step(0.62, r.z);
float shape = lerp(blob * blob, blob * (0.30 * blob + drop), Drops);
return shape * Opacity * saturate((Behind - Here) / 12.0);
""", F1, UV=m.node(unreal.MaterialExpressionTextureCoordinate), Opacity=own(0), Drops=own(1), Seed=own(2),
             Behind=m.node(unreal.MaterialExpressionSceneDepth), Here=m.node(unreal.MaterialExpressionPixelDepth)), P.MP_OPACITY)
m.save()
