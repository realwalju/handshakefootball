"""Builds the goal: SM_GoalFrame, its paint, and the netting material that AFootballGoal stretches over it.

  python Tools/td.py script Tools/make_goal.py --rendering
"""
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import unreal
from asset_tools import F1, F3, Material, Mesh, P

# As in TouchlineTypes.h. In the goal's own space X points into the net and Y runs along the goal line.
POST_Y, BAR_Z, POST = 372.0, 250.0, 6.0
TOP_DEPTH, DEPTH = 95.0, 220.0


def make_paint():
    m = Material("M_GoalFrame", used_with_nanite=True)
    m.out(P.MP_BASE_COLOR, m.hlsl("""
// White, with the green and brown of the turf rubbed into the lowest part.
float Low = saturate(1 - At.z / 16);
return lerp(float3(0.80, 0.81, 0.80), float3(0.34, 0.37, 0.20), 0.45 * Low * Low);
""", F3, dict(At=m.node("WorldPosition"))))
    m.out(P.MP_ROUGHNESS, 0.32)
    return m.save()


def make_netting():
    m = Material("M_GoalNet", blend_mode=unreal.BlendMode.BLEND_MASKED, two_sided=True, tangent_space_normal=False,
                 shading_model=unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
    uv = m.node("TextureCoordinate")
    m.out(P.MP_OPACITY_MASK, m.hlsl("""
// Hexagonal mesh, UV in centimetres. Distance to the nearest cord, then how much of the pixel that cord covers:
// far away a cord is much thinner than a pixel, and dithering lets temporal anti-aliasing blend it.
const float Cell = 12;
const float2 S = float2(1, 1.7320508);
float2 At = UV / Cell;
float4 C = floor(float4(At, At - float2(0.5, 1)) / S.xyxy) + 0.5;
float4 H = float4(At - C.xy * S, At - (C.zw + 0.5) * S);
float2 Q = abs(dot(H.xy, H.xy) < dot(H.zw, H.zw) ? H.xy : H.zw);
float Away = (0.5 - max(dot(Q, S * 0.5), Q.x)) * Cell;
float Pixel = max(max(length(DDX(UV)), length(DDY(UV))), 0.02);
float HalfCord = clamp(0.5 * Pixel, 0.24, 0.45); // a pixel wide for as long as that is not too coarse
float Cover = saturate((HalfCord - Away) / Pixel + 0.5) - saturate((-HalfCord - Away) / Pixel + 0.5);
Cover = lerp(Cover, 4 * HalfCord / Cell, smoothstep(0.35 * Cell, Cell, Pixel));
// The anti-aliasing's own counter: unlike the frame index it keeps running while the game is paused.
return Cover > InterleavedGradientNoise(Parameters.SvPosition.xy, View.TemporalAAParams.x) ? 1 : 0;
""", F1, dict(UV=uv)))
    m.out(P.MP_BASE_COLOR, (0.78, 0.79, 0.78))
    m.out(P.MP_SUBSURFACE_COLOR, (0.30, 0.31, 0.30))
    # A cord is round, so on average it faces whoever is looking at it.
    m.out(P.MP_NORMAL, m.hlsl("return normalize(Eye + float3(0, 0, 0.5));", F3, dict(Eye=m.node("CameraVectorWS"))))
    m.out(P.MP_ROUGHNESS, 0.6)
    # The second and third UVs say where each knot was in the last frame. Without them temporal anti-aliasing would
    # blend cords this thin away as soon as they swing.
    back = m.hlsl("return float3(XY, Z.x) * (View.GameTime > View.PrevFrameGameTime);", F3,
                  dict(XY=m.node("TextureCoordinate", coordinate_index=1), Z=m.node("TextureCoordinate", coordinate_index=2)))
    turned = m.node("Transform", transform_source_type=unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_LOCAL,
                    transform_type=unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    m.link(back, turned)
    before = m.node("PreviousFrameSwitch")
    m.link(m.node("Constant3Vector"), before, "Current Frame")
    m.link(turned, before, "Previous Frame")
    m.out(P.MP_WORLD_POSITION_OFFSET, before)
    m.save()


def make_frame(paint):
    g = Mesh(("Paint", paint))
    for side in (-1, 1):
        y = side * POST_Y
        g.tube([(0, y, 0), (0, y, BAR_Z)], POST, 32)
        # Bent tube that carries the side of the net: back from the top of the post, then down to the turf.
        down = math.atan2(BAR_Z, DEPTH - TOP_DEPTH)
        bend = 14.0
        reach = bend * math.tan(down / 2)
        path = [(3, y, BAR_Z)]
        for i in range(9):
            a = down * i / 8
            path.append((TOP_DEPTH - reach + bend * math.sin(a), y, BAR_Z - bend + bend * math.cos(a)))
        path.append((DEPTH, y, 2.5))
        g.tube(path, 2.4)
        g.tube([(3, y, 2.5), (DEPTH, y, 2.5)], 2.4)
    g.tube([(0, -POST_Y, BAR_Z), (0, POST_Y, BAR_Z)], POST, 32)
    g.tube([(DEPTH, -POST_Y, 2.5), (DEPTH, POST_Y, 2.5)], 2.4)
    for side in (-1, 1):
        g.sphere((0, side * POST_Y, BAR_Z), POST)
    # The cable along the back of the roof that the net hangs from.
    g.tube([(TOP_DEPTH, POST_Y * t / 16, BAR_Z - 5 * (1 - (t / 16) ** 2)) for t in range(-16, 17)], 0.45, 8)
    g.save("SM_GoalFrame")


if __name__ == "__main__":
    make_frame(make_paint())
    make_netting()
