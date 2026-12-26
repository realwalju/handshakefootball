# Builds the spectators and their shader in /Game/Touchline.
# Run with: python Tools/sculpt_fans.py && python Tools/td.py script Tools/make_crowd.py --rendering
#
# The figures stand with their arms held out. M_Crowd poses them in the vertex shader (sit, stand, clap,
# arms up, jump), so one mesh serves every mood.
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from asset_kit import *

# The helpers sit in a struct because shader compiles never finish when they are in the node's Preamble.
# Data: x fervour (above 1.5: holds a scarf up), y team (0 neutral, 1 coral, 2 sky). Mood: coral, sky, songs, ball watching.
POSE = """
struct FBones
{
	float3 Swing(float3 v, float3 a, float3 b) { float c = dot(a, b); float3 k = cross(a, b); return v * c + cross(k, v) + k * dot(k, v) / (1.0001 + c); }
	float3 Pitch(float3 v, float a) { float s, c; sincos(a, s, c); return float3(v.x * c - v.z * s, v.y, v.x * s + v.z * c); }
	float3 Yaw(float3 v, float a) { float s, c; sincos(a, s, c); return float3(v.x * c - v.y * s, v.x * s + v.y * c, v.z); }
} Bones;
float fervour = Data.x;
bool holder = fervour > 1.5;
float mood = Data.y < 0.5 ? 0.12 + 0.6 * max(Mood.x, Mood.y) : (Data.y < 1.5 ? Mood.x : Mood.y);
float4 r = frac(R * float4(1.0, 57.31, 113.7, 271.9));
float stand = holder ? 1.0 : smoothstep(-0.05, 0.05, mood + fervour - 1.0);
float up = holder ? 1.0 : stand * smoothstep(0.0, 0.14, mood - 0.6 - 0.28 * r.y);
float clap = (1.0 - up) * saturate((mood * 1.5 - 0.3 - r.z) * 6.0);
float bounce = stand * saturate((mood - 0.72) * 4.0) * (0.35 + 0.65 * r.w);
float song = stand * Mood.z * (Data.y > 0.5 ? 1.0 : 0.15);

float side = P.y >= 0.0 ? 1.0 : -1.0;
float beat = T * (12.5 + r.z);
float phase = r.x * 6.283;
float breath = sin(T * (1.1 + 0.5 * r.y) + phase);

// Arms: directions of upper arm and forearm for a right-hand (+y) arm, mirrored below.
float swing = sin(beat + phase) * 0.5 + 0.5;
bool folded = r.w > 0.72;
float3 lapU = folded ? float3(0.42, 0.10, -0.90) : float3(0.50, 0.12, -0.86);
float3 lapF = folded ? float3(0.42, -0.90, 0.12) : float3(0.86, -0.28, -0.42);
float3 hangU = float3(0.06, 0.16, -1.0), hangF = r.z > 0.6 ? float3(0.55, -0.62, -0.55) : float3(0.2, 0.02, -1.0);
float3 U = lerp(lapU, hangU, folded ? 0.0 : stand), F = lerp(lapF, hangF, folded ? 0.0 : stand);
if (!holder && r.w < 0.14 && side > 0.0) { U = lerp(float3(0.62, -0.10, -0.62), U, stand); F = lerp(float3(-0.02, -0.40, 0.90), F, stand); }  // chin in hand
else if (!holder && r.w < 0.24 && Data.y < 0.5) { U = float3(0.42, 0.02, -0.88); F = float3(0.80, -0.42, 0.42); }  // looking through a phone
U = lerp(U, float3(0.45, 0.15, -0.85), clap);
F = lerp(F, float3(0.72, lerp(-0.62, -0.12, swing), 0.38), clap);
float wave = sin(beat * 0.5 + phase + side * 0.6);
float raise = holder || r.x > 0.3 || side > 0.0 ? up : 0.0;
U = lerp(U, holder ? float3(0.15, 0.62, 0.72) : float3(0.12, 0.38 + 0.1 * r.w, 0.9), raise);
F = lerp(F, holder ? float3(0.05, 0.10, 1.0) : float3(0.05 + 0.16 * wave, 0.12 + 0.2 * wave, 1.0), raise);
U = normalize(U); F = normalize(F);
float3 A = float3(0.0, 0.866, -0.5);
float3 m = float3(P.x, abs(P.y), P.z), mn = float3(N.x, N.y * side, N.z);  // work on the right-hand side
float w1 = saturate(Chain.x), w2 = saturate(Chain.x - 1.0);
float3 shoulder = float3(0.0, 19.0, 142.0 + 4.0 * raise), restElbow = float3(0.0, 19.0, 142.0) + A * 28.0;
float3 elbow = shoulder + U * 28.0;
float3 q = lerp(m, lerp(shoulder + Bones.Swing(m - float3(0.0, 19.0, 142.0), A, U), elbow + Bones.Swing(m - restElbow, A, F), w2), w1);
float3 qn = lerp(mn, lerp(Bones.Swing(mn, A, U), Bones.Swing(mn, A, F), w2), w1);
if (Strip > 0.5)
{
	float u = Strip - 1.0;
	float3 hand = elbow + F * 33.0;
	q = float3(hand.x + 3.0 + 2.0 * sin(u * 9.0 + T * 3.0 + phase), lerp(-1.0, 1.0, u) * (hand.y + 8.0) * side, hand.z + (P.z - 100.0) - 26.0 * u * (1.0 - u));
	qn = N;
}
q.y *= side; qn.y *= side;

// Body above the hips: lean, sway with the song, turn towards the ball.
float above = Strip > 0.5 ? 1.0 : max(w1, smoothstep(86.0, 118.0, P.z));
float head = Strip > 0.5 ? 0.0 : smoothstep(149.0, 158.0, P.z) * (1.0 - w1);
float look = clamp(atan2(Ball.y, max(Ball.x, 1.0)), -1.0, 1.0);
float lean = (1.0 - stand) * (0.02 + 0.32 * r.y * r.y + 0.12 * Mood.w) + 0.05 * stand - 0.06 * up;
float roll = 0.02 * breath + song * 0.10 * sin(T * 2.4);
float turn = look * (0.25 * above + 0.5 * head) + 0.12 * sin(T * 0.23 + phase * 3.0) * head;
q.z += breath * 0.35 * above;
q.xy = Bones.Yaw(q, turn).xy; qn = Bones.Yaw(qn, turn);
float3 hip = float3(0.0, 0.0, 90.0);
q = lerp(q, hip + Bones.Pitch(q - hip, -lean), above); qn = lerp(qn, Bones.Pitch(qn, -lean), above);
q.y += roll * max(0.0, q.z - 70.0);

// Legs: the feet stay put while the hips drop onto the seat.
float bend = (1.0 - stand) * 1.45 + bounce * 0.25 * (0.5 + 0.5 * sin(beat + phase));
float l1 = saturate(Chain.y), l2 = saturate(Chain.y - 1.0);
float3 joint = float3(0.0, P.y, 90.0), knee = float3(0.5, P.y, 49.0);
float3 bentKnee = joint + Bones.Pitch(knee - joint, bend);
float3 leg = lerp(joint + Bones.Pitch(P - joint, bend), bentKnee + (P - knee), l2);
q = lerp(q, leg, l1);
qn = lerp(qn, lerp(Bones.Pitch(N, bend), N, l2), l1);
float jump = bounce * (6.0 + 16.0 * r.y) * pow(abs(sin(beat * 0.5 + phase)), 0.8);
q += float3(33.0 - bentKnee.x, 0.0, -41.0 * (1.0 - cos(bend)) + jump);

Normal = normalize(qn);
Drawn = q;
return q - P;
"""

LOOK = """
float4 r = frac(R * float4(1.0, 57.31, 113.7, 271.9));
float skin = step(0.5, Mask.r), legs = step(0.5, Mask.g), hair = step(0.5, Mask.b), extra = step(0.5, Extra);
float3 club = Team < 0.5 ? lerp(Top, 0.6, r.z) : (Team < 1.5 ? float3(0.62, 0.075, 0.045) : float3(0.10, 0.36, 0.66));
float3 c = Top;
float front = step(2.0, P.x) * step(P.z, 143.0) * (1.0 - step(0.3, Arm));
float chest = step(abs(P.z - 121.0), 5.0) * (1.0 - step(0.3, Arm));
if (Team > 0.5 && r.y < 0.50)  // replica shirts: this season's, faded ones, the pale away shirt, a dark training top
{
	c = r.x < 0.62 ? lerp(lerp(club, dot(club, 0.333), 0.35 * r.z), 0.62, chest) * lerp(0.7, 1.15, r.z)
		: (r.x < 0.80 ? lerp(0.55, club, chest) : lerp(club * 0.16, club, chest));
}
else if (r.w < 0.55) c = lerp(c, r.z < 0.5 ? 0.45 : 0.04, front * step(abs(P.y), 3.0 + 0.05 * (P.z - 95.0)));  // open jacket
float3 tone = lerp(float3(0.070, 0.036, 0.022), float3(0.50, 0.30, 0.205), pow(saturate(Skin), 0.8));
if (r.y < 0.35 && Arm > 1.15) c = tone;  // short sleeves
float3 denim = r.z < 0.45 ? float3(0.028, 0.042, 0.085) : (r.z < 0.75 ? 0.018 : (r.z < 0.9 ? float3(0.17, 0.13, 0.085) : 0.10));
float h = frac(Skin * 7.7 + r.x);
float3 locks = Skin < 0.45 || h < 0.35 ? 0.010 : (h < 0.72 ? float3(0.055, 0.028, 0.014) : (h < 0.88 ? float3(0.30, 0.19, 0.085) : 0.34));
c = lerp(c, denim, legs);
c = lerp(c, locks, hair * (1.0 - legs));
c = lerp(c, r.w < 0.4 ? 0.55 : 0.02, hair * legs);
float face = min(length((P - float3(11.0, 0.0, 167.2)) * float3(0.6, 1.0, 1.9) - float3(0.0, clamp(P.y, -1.0, 1.0) * 3.1, 0.0)) - 1.25,
	length((P - float3(11.0, 0.0, 157.6)) * float3(0.5, 0.45, 1.7)) - 1.0);
tone *= lerp(0.35, 1.0, saturate(face * 2.0 + 0.5));
c = lerp(c, tone, skin);
float band = Strip > 0.5 ? frac((Strip - 1.0) * 6.0) : frac(P.z / 13.0);
c = lerp(c, lerp(club, 0.62, step(0.62, band)), extra);
return c;
"""


def crowd_material():
    # A displaced vertex can end up this far from its resting place: arms down, seated, or jumping.
    m = Material("M_Crowd", tangent_space_normal=False, max_world_position_offset_displacement=110.0)
    rest = m.node(unreal.MaterialExpressionLocalPosition, included_offsets=unreal.PositionIncludedOffsets.EXCLUDE_OFFSETS,
                  local_origin=unreal.LocalPositionOrigin.INSTANCE)
    normal = m.node(unreal.MaterialExpressionPreSkinnedNormal)
    ball = m.node(unreal.MaterialExpressionTransformPosition, transform_source_type=unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD,
                  transform_type=unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
    m.wire(m.color("Ball", (0.0, 0.0, 0.0)), ball)
    chain, extra = m.uv(0), m.uv(1)
    split = lambda uv, green: m.node(unreal.MaterialExpressionComponentMask, r=not green, g=green, b=False, a=False)
    scarf, strip = split(extra, False), split(extra, True)
    m.wire(extra, scarf)
    m.wire(extra, strip)
    arm = split(chain, False)
    m.wire(chain, arm)
    rand = m.node(unreal.MaterialExpressionPerInstanceRandom)
    data = m.node(unreal.MaterialExpressionAppendVector)
    m.wire(m.custom_data(4), data, "A")
    m.wire(m.custom_data(3), data, "B")
    mood = m.color("Mood", (0.2, 0.2, 0.0))
    pose = m.hlsl(POSE, F3, outputs={"Normal": F3, "Drawn": F3}, P=rest, N=normal, Chain=chain, Strip=strip,
                  R=rand, Data=data, Mood=(mood, "RGBA"), Ball=ball, T=m.time())

    def to_world(source):
        n = m.node(unreal.MaterialExpressionTransform, transform_source_type=unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE,
                   transform_type=unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        m.wire(source, n)
        return n

    m.out(to_world(pose), P.MP_WORLD_POSITION_OFFSET)
    shape = m.pixel(to_world((pose, "Normal")))
    m.out(m.hlsl("return normalize(N);", F3, N=shape), P.MP_NORMAL)
    color = m.node(unreal.MaterialExpressionVertexColor)
    top = m.node(unreal.MaterialExpressionPerInstanceCustomData3Vector, data_index=0)
    look = m.hlsl(LOOK, F3, P=m.pixel(rest), R=rand, Mask=color, Extra=scarf, Strip=strip, Arm=arm, Top=top, Team=m.custom_data(3), Skin=m.custom_data(5))
    # Seats and neighbours close out the light towards the feet.
    shade = m.hlsl("return Ao * lerp(0.15, 1.0, smoothstep(5.0, 105.0, Drawn.z));", F1, Ao=(color, "A"), Drawn=m.pixel((pose, "Drawn")))
    m.out(m.hlsl("return C * lerp(0.35, 1.0, S);", F3, C=look, S=shade), P.MP_BASE_COLOR)
    m.out(shade, P.MP_AMBIENT_OCCLUSION)
    m.out(0.85, P.MP_ROUGHNESS)
    m.out(0.25, P.MP_SPECULAR)
    return m.save()


def fan(name, material, sculpture, holds_scarf=False):
    with open(os.path.join(HERE, "..", "Saved", "Fans", sculpture + ".json")) as f:
        s = json.load(f)
    mesh = Mesh(material)
    mesh.add(0, *(s[key] for key in ("points", "normals", "triangles")), colors=s["colors"], uv0=s["uv0"], uv1=s["uv1"])
    if holds_scarf:
        # Hangs in front of the hands; the shader stretches it between them.
        for side in (1.0, -1.0):
            strip = [(14.0, 70.0 * (2 * u / 12 - 1), 100.0 + 9.0 * (2 * v - 1)) for u in range(13) for v in range(2)]
            mesh.add(0, strip, [(side, 0.0, 0.0)] * 26, [t for u in range(12) for t in ((2 * u, 2 * u + 1, 2 * u + 3), (2 * u, 2 * u + 3, 2 * u + 2))],
                     uv1=[(1.0, 1.0 + u / 12) for u in range(13) for v in range(2)], colors=[(0.0, 0.0, 0.0, 1.0)] * 26)
    mesh.save(name)


crowd = crowd_material()
fan("SM_Fan_Man", crowd, "man")
fan("SM_Fan_Woman", crowd, "woman")
fan("SM_Fan_Cap", crowd, "cap")
fan("SM_Fan_Scarf", crowd, "scarf")
fan("SM_Fan_ScarfUp", crowd, "cap", holds_scarf=True)
