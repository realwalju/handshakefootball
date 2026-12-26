"""Builds the marks that show which player a person controls: a ring on the turf and an arrow above the head.

Both fade when the picture is a close-up, and with Show.

Run with:  python Tools/td.py script Tools/make_markers.py --rendering"""
import os
import sys
import unreal

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from players.materials import F1, F3, Graph, P

FOLDER = "/Game/Touchline"

# How much of the world the picture's height spans at this distance, cm: about 2000 from the gantry, 250 in a close-up.
FADE = "float Shown = Show * smoothstep(800, 1300, 2 * length(Away) * ResolvedView.ClipToView[1][1]);"

# UV spans the 150 cm quad. The line never gets thinner than a pixel and a half on screen.
RING = """
float R = length(UV - 0.5) * 150, Pixel = fwidth(R);
float Off = abs(R - 52), Half = max(1.7, 0.8 * Pixel);
float Line = saturate((Half - Off) / max(Pixel, 0.01) + 0.5);
float Glow = exp(-Off / 5.0) * 0.4 * smoothstep(75, 60, R);
Opacity = saturate(max(Line * 0.95, Glow)) * Shown;
return lerp(Color, 1, Line * 0.45);
"""

# The quad turns to the camera and is at least so many pixels wide, however far away.
FACE_CAMERA = """
float Pixels = 2 * length(Away) * ResolvedView.ClipToView[0][0] * ResolvedView.ViewSizeAndInvSize.z;
float Size = max(24, 24 * Pixels);
return ((UV.x - 0.5) * ResolvedView.ViewRight + (0.5 - UV.y) * ResolvedView.ViewUp) * Size - Corner;
"""

# A triangle with rounded corners that points down, with a dark rim to stand out from the crowd.
ARROW = """
float2 q = (UV - float2(0.5, 0.40)) * 2;
float Pixel = fwidth(q.x);
q.x = abs(q.x);
float D = max(dot(q, normalize(float2(1.0, 0.86))) - 0.40, -q.y - 0.36);
float Body = saturate(-D / Pixel + 0.5), Rim = saturate((0.14 - D) / Pixel + 0.5);
Opacity = max(Body, Rim * 0.55) * Shown;
return Color * Body;
"""


def marker(name, code, offset):
    g = Graph(FOLDER, name, unreal.MaterialShadingModel.MSM_UNLIT, skeletal=False)
    for key, value in (("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT), ("output_translucent_velocity", True)):
        g.material.set_editor_property(key, value)
    middle, eye = (g.node(cls) for cls in (unreal.MaterialExpressionObjectPositionWS, unreal.MaterialExpressionCameraPositionWS))
    paint = g.code(FADE + code, F3, ("Opacity",), UV=g.uv(), Color=g.color("Color", (0.8, 0.8, 0.8)), Show=g.scalar("Show", 1.0), Away=g.minus(eye, middle))
    bright = g.node(unreal.MaterialExpressionEyeAdaptationInverse)
    g.out(g.code("return Paint * Bright;", F3, Paint=paint, Bright=bright), P.MP_EMISSIVE_COLOR)
    g.out(paint, P.MP_OPACITY, "Opacity")
    g.out(offset(g), P.MP_WORLD_POSITION_OFFSET)
    return g


def on_turf(g):
    """Keeps the ring on the ground when the player jumps."""
    height = g.node(unreal.MaterialExpressionComponentMask, r=False, g=False, b=True, a=False)
    g.link(g.node(unreal.MaterialExpressionWorldPosition), height)
    return g.code("return float3(0, 0, 1.5 - Z);", F3, Z=height)


def to_camera(g):
    here, middle, eye = (g.node(cls) for cls in (unreal.MaterialExpressionWorldPosition, unreal.MaterialExpressionObjectPositionWS, unreal.MaterialExpressionCameraPositionWS))
    return g.code(FACE_CAMERA, F3, UV=g.uv(), Corner=g.minus(here, middle), Away=g.minus(eye, middle))


marker("M_PlayerRing", RING, on_turf).save()
arrow = marker("M_PlayerArrow", ARROW, to_camera)
arrow.material.set_editor_property("disable_depth_test", True)
arrow.save()
