"""Builds the match ball SM_Ball with its 32 stitched panels, and the soft shadow that is laid on the turf below it.

  python Tools/td.py script Tools/make_ball.py --rendering
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import unreal
from asset_tools import F1, F3, Material, Mesh, P

RADIUS = 11.0  # BallRadiusCm in TouchlineTypes.h


def make_leather():
    m = Material("M_Ball", tangent_space_normal=False)
    at = m.node("LocalPosition")
    skin = m.hlsl("""
// 12 pentagons and 20 hexagons: each point belongs to the panel whose plane it reaches first. The runner-up is the
// panel across the nearest seam. Distances are in centimetres on the surface.
const float R = 11;
const float2 Pent = float2(0.5257311, 0.8506508) / 0.9392337; // over the distance of the panel's plane from the centre
const float2 Hex = float2(0.3568221, 0.9341724) / 0.9149575;
float3 N = normalize(At);
float4 First = float4(0, 0, 0, -9), Second = First;
#define PANEL(Way) { float4 K = float4(Way, dot(N, Way)); if (K.w > First.w) { Second = First; First = K; } else if (K.w > Second.w) Second = K; }
[unroll] for (int i = 0; i < 4; ++i)
{
	float2 S = float2(i & 1 ? 1 : -1, i & 2 ? 1 : -1);
	PANEL(float3(0, S * Pent)) PANEL(float3(S * Pent, 0)) PANEL(float3(S.y * Pent.y, 0, S.x * Pent.x))
}
float Five = First.w;
[unroll] for (int j = 0; j < 4; ++j)
{
	float2 S = float2(j & 1 ? 1 : -1, j & 2 ? 1 : -1);
	PANEL(float3(0, S * Hex.yx)) PANEL(float3(S * Hex.yx, 0)) PANEL(float3(S.y * Hex.x, 0, S.x * Hex.y))
	PANEL(float3(S, 1) * 0.5773503 / 0.9149575) PANEL(float3(S, -1) * 0.5773503 / 0.9149575)
}
float3 Apart = First.xyz - Second.xyz;
float Seam = R * (First.w - Second.w) / length(Apart);
bool IsFive = abs(length(First.xyz) - 1 / 0.9392337) < 0.005;
float Pixel = max(max(length(DDX(At)), length(DDY(At))), 0.005);

// A dark patch on every pentagon and a thin coral band round it. The band goes when it is too fine to see, so that
// from the broadcast camera the ball is white with spots and not pink. The spots grow paler as well: dark ones would
// eat holes into its outline against the turf.
float Edge = IsFive ? -Seam : R * (First.w - Five) / 0.692;
float Patch = saturate((-0.45 - Edge) / Pixel + 0.5);
float Band = saturate((Edge - 1.0) / Pixel + 0.5) * saturate((1.6 - Edge) / Pixel + 0.5) * saturate(1.6 - 2 * Pixel);
float3 Colour = lerp(float3(0.76, 0.77, 0.76), float3(0.72, 0.09, 0.035), Band);
Colour = lerp(Colour, float3(0.016, 0.022, 0.06), Patch * lerp(1, 0.4, saturate(Pixel - 0.4)));

// The seam is a rounded groove 3 mm wide; from afar it is only a faint line.
float Deep = exp(-Seam * Seam / 0.022);
float Near = saturate(1.5 - Pixel / 0.25);
Colour *= 1 - 0.62 * Deep * Near;
float3 Slope = Apart / length(Apart);
Bent = normalize(N - (Slope - N * dot(Slope, N)) * 9 * Seam * Deep * Near * (Seam < 0.4 ? 1 : 0));

// Fine grain, and turf rubbed off on it.
float3 G = At * 9;
float Grain = sin(G.x * 3.1 + sin(G.y * 2.3)) * sin(G.y * 2.9 + sin(G.z * 2.1)) * sin(G.z * 3.3 + sin(G.x * 1.9));
float Smear = saturate(sin(At.x * 0.55 + 1.3 * sin(At.y * 0.8)) * sin(At.z * 0.6 + 1.1 * sin(At.x * 0.7 + 2)) * 1.4 - 0.25);
Colour = lerp(Colour, float3(0.10, 0.10, 0.045), 0.22 * Smear * (0.8 + 0.2 * Grain));
Rough = 0.34 + 0.25 * Smear + 0.12 * Deep + 0.04 * Grain * saturate(1 - Pixel / 0.1);
return Colour;
""", F3, dict(At=at), dict(Bent=F3, Rough=F1))
    m.out(P.MP_BASE_COLOR, skin)
    m.out(P.MP_ROUGHNESS, skin, "Rough")
    turned = m.node("Transform", transform_source_type=unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_LOCAL,
                    transform_type=unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    m.link(skin, turned, output="Bent")
    m.out(P.MP_NORMAL, turned)
    return m.save()


def make_shadow():
    m = Material("M_BallShadow", material_domain=unreal.MaterialDomain.MD_DEFERRED_DECAL, blend_mode=unreal.BlendMode.BLEND_TRANSLUCENT)
    m.out(P.MP_BASE_COLOR, (0.0, 0.0, 0.0))
    colour = m.node("DecalColor")
    m.out(P.MP_OPACITY, m.hlsl("float2 D = UV * 2 - 1; float R = saturate(1 - dot(D, D)); return Strength * R;", F1,
                               dict(UV=m.node("TextureCoordinate"), Strength=(colour, "A"))))
    m.save()


if __name__ == "__main__":
    ball = Mesh(("Leather", make_leather()))
    ball.sphere((0, 0, 0), RADIUS, 96)
    ball.save("SM_Ball", nanite=False)
    make_shadow()
