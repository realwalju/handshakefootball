"""Builds the turf: M_Turf for the surface. Textures come from make_pitch_textures.py.

  python Tools/td.py script Tools/make_turf.py --rendering
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from asset_tools import F1, F3, Material, P, texture

# Used by both the surface and the blades that stand on it, so the two always agree. Centimetres; sizes as in
# TouchlineTypes.h.
TURF = r"""
#ifndef TURF_FUNCTIONS
#define TURF_FUNCTIONS

// Which way the mower went, 1 or -1 along Y, passing through 0 at the seams. The runs line up with the goal
// area, the penalty spot and the penalty area (5.5 m each), with twelve of 6 m between the two boxes.
float TurfRun(float X)
{
	float A = abs(X);
	bool bBox = A > 3600;
	float U = bBox ? 6 + (A - 3600) / 550 : A / 600;
	float F = frac(U);
	float Edge = min(F, 1 - F) * (bBox ? 550 : 600);
	return ((uint(U) & 1) ? -1 : 1) * (X < 0 ? -1 : 1) * smoothstep(0, 26, Edge);
}

void TurfNearer(inout float3 Best, float Distance, float2 Across)
{
	if (Distance < Best.x) Best = float3(Distance, Across);
}

// Distance to the middle of the nearest painted line, and the direction across it.
float3 TurfMarking(float2 At)
{
	float2 Q = abs(At);
	float2 Way = float2(At.x < 0 ? -1 : 1, At.y < 0 ? -1 : 1);
	float3 Best = float3(1e5, 1, 0);
	if (Q.y < 3406) TurfNearer(Best, min(Q.x, abs(Q.x - 5250)), float2(1, 0));		// halfway and goal lines
	if (Q.x < 5256) TurfNearer(Best, abs(Q.y - 3400), float2(0, 1));					// touchlines
	if (Q.y < 2026) TurfNearer(Best, abs(Q.x - 3600), float2(1, 0));					// penalty area
	if (Q.y < 922) TurfNearer(Best, abs(Q.x - 4700), float2(1, 0));					// goal area
	if (Q.x > 3594 && Q.x < 5256) TurfNearer(Best, abs(Q.y - 2020), float2(0, 1));
	if (Q.x > 4694 && Q.x < 5256) TurfNearer(Best, abs(Q.y - 916), float2(0, 1));

	float2 S = Q - float2(4150, 0);													// penalty spot and arc
	float R = length(S);
	float2 Out = S * Way / max(R, 0.01);
	if (Q.x < 3600) TurfNearer(Best, abs(R - 915), Out);
	TurfNearer(Best, max(R - 5, 0), Out);
	R = length(At);																	// centre spot and circle
	Out = At / max(R, 0.01);
	TurfNearer(Best, abs(R - 915), Out);
	TurfNearer(Best, max(R - 5, 0), Out);
	S = Q - float2(5250, 3400);														// corner arcs
	R = length(S);
	if (S.x < 0 && S.y < 0) TurfNearer(Best, abs(R - 100), S * Way / max(R, 0.01));
	return Best;
}

// Dashed edge of the two technical areas, in front of the dugouts on the far side.
float3 TurfTechnicalArea(float2 At)
{
	float2 Q = float2(abs(abs(At.x) - 1150), -At.y);
	float3 Best = float3(1e5, 1, 0);
	if (Q.x < 484 && frac(At.x / 80) < 0.5) TurfNearer(Best, abs(Q.y - 3500), float2(0, 1));
	if (Q.y > 3500 && Q.y < 3850 && frac((Q.y - 3500) / 80) < 0.5) TurfNearer(Best, abs(Q.x - 480), float2(1, 0));
	return Best;
}

// Share of a pixel covered by a line of the given half width. Step holds the pixel's two sides on the ground.
// This is the exact area under a box filter, so a line keeps its weight however far away it is.
// The spray of the marking machine never leaves an edge sharper than a centimetre.
float TurfCover(float3 Line, float HalfWidth, float4 Step)
{
	float Pixel = max(abs(dot(Line.yz, Step.xy)) + abs(dot(Line.yz, Step.zw)), 1.2);
	return saturate((HalfWidth - Line.x) / Pixel + 0.5) - saturate((-HalfWidth - Line.x) / Pixel + 0.5);
}

// Where boots wear the grass: goalmouths, spots, and the strips the two assistant referees run up and down.
float TurfTraffic(float2 At)
{
	float2 Q = abs(At);
	float2 Mouth = (Q - float2(5080, 0)) / float2(200, 300);
	float2 Spot = (Q - float2(4150, 0)) / 90;
	float2 Middle = At / float2(230, 260);
	float Strip = (Q.y - 3475) / 40;
	return exp(-dot(Mouth, Mouth)) + 0.45 * exp(-dot(Spot, Spot)) + 0.5 * exp(-dot(Middle, Middle))
		+ (At.x * At.y < 0 ? 0.35 * exp(-Strip * Strip) * smoothstep(5400, 4600, Q.x) : 0);
}

struct FTurf
{
	float3 Color;	// of whole blades, before light and shade between them
	float Run;		// which way they lean along Y
	float Thin;		// worn away, 0..1
	float Lawn;		// 1 on the grass, 0 on the artificial surround
	float Rubbed;	// how much paint boots and dew have taken off a line here, 0..1
};

// Eye points from the ground to the camera. Step is as for TurfCover.
FTurf TurfAt(float2 At, float4 Step, float3 Eye, Texture2D Noise, SamplerState NoiseSampler)
{
	float4 Broad = Texture2DSampleGrad(Noise, NoiseSampler, float2(At.x + At.y * 0.4, At.y - At.x * 0.4) / 5300, Step.xy / 5300, Step.zw / 5300);
	float4 Mid = Texture2DSampleGrad(Noise, NoiseSampler, At / 1130, Step.xy / 1130, Step.zw / 1130);
	float4 Fine = Texture2DSampleGrad(Noise, NoiseSampler, At.yx / 310, Step.yx / 310, Step.wz / 310);
	float Streak = Texture2DSampleGrad(Noise, NoiseSampler, At / float2(640, 5200), Step.xy / float2(640, 5200), Step.zw / float2(640, 5200)).b;

	FTurf T;
	T.Lawn = saturate(min(5720 - abs(At.x), 3740 - abs(At.y)) / max(length(Step.xy) + length(Step.zw), 1) + 0.5);
	float Wide = Texture2DSampleGrad(Noise, NoiseSampler, float2(At.y - At.x * 0.3, At.x + At.y * 0.3) / 14700 + 0.37, Step.yx / 14700, Step.wz / 14700).r;
	// The mower wanders a little, and the tufts at the seam lean either way.
	T.Run = TurfRun(At.x + (Mid.r - 0.5) * 30 + (Fine.g - 0.5) * 26) * T.Lawn * (0.8 + 0.4 * Wide);

	// Blades leaning away show their lit backs, blades leaning this way show their tips and the shade beneath.
	float Away = -T.Run * Eye.y;
	T.Color = lerp(float3(0.044, 0.088, 0.024), float3(0.057, 0.111, 0.029), 0.5 + 0.5 * Away);

	float Health = saturate(0.55 * Broad.r + 0.45 * Mid.r);
	T.Color *= lerp(float3(1.22, 1.06, 0.88), float3(0.82, 0.94, 1.04), Health);
	T.Color *= lerp(float3(1.20, 1.08, 1.02), float3(0.82, 0.92, 0.98), Wide);
	T.Color *= 1 + 0.16 * (Mid.g - 0.5) + 0.22 * (Fine.g - 0.5) + 0.12 * (Streak - 0.5);

	float Traffic = TurfTraffic(At);
	T.Thin = saturate(Traffic * 1.5 - 0.55 * Fine.g - 0.45 * Mid.g + 0.1) * saturate(Traffic * 4);
	T.Color = lerp(T.Color, float3(0.105, 0.098, 0.040), 0.62 * T.Thin);
	T.Color = lerp(T.Color, float3(0.078, 0.066, 0.034), 0.55 * saturate(Mid.a * (0.35 + 1.6 * Traffic)));

	T.Rubbed = saturate(0.9 * Mid.g + 0.7 * Fine.g + 0.5 * Broad.g - 0.55);

	float3 Artificial = float3(0.026, 0.060, 0.019) * (0.9 + 0.2 * Fine.g);
	T.Color = lerp(Artificial, T.Color, T.Lawn);
	return T;
}

static const float3 TurfWhite = float3(0.70, 0.71, 0.67);
#endif
"""


def make_turf(blades, noise):
    m = Material("M_Turf", tangent_space_normal=False)
    surface = m.hlsl(r"""
float4 Step = float4(DDX(At.xy), DDY(At.xy));
float4 Mip = Step * exp2(View.MaterialTextureMipBias);
FTurf T = TurfAt(At.xy, Mip, Eye, Noise, NoiseSampler);

// The blades in the picture lean towards +V, so turn it round where the mower came back.
float2 Way = float2(1, T.Run < 0 ? -1 : 1);
float4 B = Texture2DSampleGrad(Blades, BladesSampler, At.xy * Way / 100, Mip.xy * Way / 100, Mip.zw * Way / 100);
float2 Tilt = (B.ba * 2 - 1) * Way;
float Shade = B.r * 2;
Shade = lerp(1, Shade, 0.9);

float3 C = lerp(float3(0.030, 0.034, 0.014), T.Color * Shade, saturate(0.25 + B.g * 3.2));

// Paint lies on the blades: it follows them at the edges and misses the deep gaps.
float2 Ragged = At.xy + Tilt * 1.1;
float Paint = TurfCover(TurfMarking(Ragged), 6, Step);
Paint = max(Paint, 0.8 * TurfCover(TurfTechnicalArea(Ragged), 4, Step));
Paint *= saturate(0.45 + B.g * 2.4) * (1 - 0.5 * T.Thin) * (1 - 0.34 * T.Rubbed);
C = lerp(C, TurfWhite * lerp(1, Shade, 0.4), Paint);

Normal = normalize(float3(Tilt * 0.8 - float2(0, 0.10 * T.Run), 1));
Occlusion = saturate(0.45 + B.g * 2);
return C;
""", F3, dict(At=m.node("WorldPosition"), Eye=m.node("CameraVectorWS"), Blades=m.tex(blades), Noise=m.tex(noise)),
                    dict(Normal=F3, Occlusion=F1), TURF)
    m.out(P.MP_BASE_COLOR, surface)
    m.out(P.MP_NORMAL, surface, "Normal")
    m.out(P.MP_AMBIENT_OCCLUSION, surface, "Occlusion")
    m.out(P.MP_ROUGHNESS, 0.85)
    m.out(P.MP_SPECULAR, 0.1)
    m.save()


if __name__ == "__main__":
    turf_blades = texture("T_TurfBlades")
    turf_noise = texture("T_TurfNoise")
    make_turf(turf_blades, turf_noise)
