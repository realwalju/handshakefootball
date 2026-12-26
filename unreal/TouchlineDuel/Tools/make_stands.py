# Builds the stadium bowl, seats, flags, trees and skyline with their materials in /Game/Touchline.
# Run with: python Tools/td.py script Tools/make_stands.py --rendering
# The shape comes from Source/TouchlineDuel/Public/StadiumLayout.h; the artwork from make_board_ads.py.
import math
import os
import random
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from asset_kit import *

with open(os.path.join(HERE, "..", "Source", "TouchlineDuel", "Public", "StadiumLayout.h")) as header:
    globals().update({name: float(value) for name, value in re.findall(r"constexpr \w+ (\w+) = ([\d.]+)f?;", header.read())})
LowerRows, UpperRows = int(LowerRows), int(UpperRows)
LowerVoms = range(int(LowerVomitoryFirst), int(LowerVomitoryLast) + 1)
UpperVoms = range(int(UpperVomitoryFirst), int(UpperVomitoryLast) + 1)

BOWL, SUITE, LAMP, LED = range(4)
# Albedo and roughness
CONCRETE, STEP, WALL = (0.26, 0.25, 0.235, 0.9), (0.32, 0.31, 0.29, 0.9), (0.16, 0.17, 0.18, 0.8)
UNDER = (0.10, 0.098, 0.092, 0.9)  # between the rows, where people and seats keep the light out
STEEL, WHITE, DECK = (0.42, 0.44, 0.46, 0.5), (0.62, 0.63, 0.64, 0.55), (0.30, 0.32, 0.34, 0.6)
PAINT, NAVY, DARK = (0.60, 0.42, 0.05, 0.7), (0.035, 0.05, 0.085, 0.5), (0.02, 0.02, 0.022, 0.9)


# ---- Materials ---------------------------------------------------------------------------------

def texture(name, srgb):
    task = unreal.AssetImportTask()
    for key, value in dict(filename=os.path.join(HERE, "textures", name + ".png"), destination_path=PATH, automated=True,
                           replace_existing=True, save=True).items():
        task.set_editor_property(key, value)
    tools.import_asset_tasks([task])
    asset = unreal.load_asset(PATH + "/" + name)
    asset.set_editor_property("srgb", srgb)
    eal.save_asset(PATH + "/" + name)
    return asset


def screen_light(m, color, strength):
    """Emissive that keeps its place next to a sunlit or floodlit scene whatever the exposure."""
    n = m.node(unreal.MaterialExpressionEyeAdaptationInverse)
    m.wire(color, n, "LightValueInput")
    m.out(m.hlsl("return C * S;", F3, C=n, S=m.scalar("Glow", strength)), P.MP_EMISSIVE_COLOR)


def bowl_material():
    m = Material("M_Bowl")
    p, color = m.world(), m.node(unreal.MaterialExpressionVertexColor)
    concrete = unreal.load_asset(PATH + "/T_Concrete")
    side = m.sample(concrete, m.hlsl("return float2(P.x + P.y, P.z) / 520.0;", F2, P=p), srgb=False)
    top = m.sample(concrete, m.hlsl("return P.xy / 610.0;", F2, P=p), srgb=False)
    m.out(m.hlsl("return C * lerp(1.0, 0.45 + (N.z > 0.5 ? T : S) * 1.1, smoothstep(0.5, 0.75, Rough));", F3, C=color, T=top, S=side,
                 N=m.node(unreal.MaterialExpressionVertexNormalWS), Rough=(color, "A")), P.MP_BASE_COLOR)
    m.out((color, "A"), P.MP_ROUGHNESS)
    return m.save()


def suite_material():
    # Glazed boxes between the tiers, four panes to a room. The rooms are only painted: each pixel follows the line of
    # sight to the wall, floor or ceiling it would meet. Entrances lead to a lit corridor.
    m = Material("M_Suite")
    room = m.hlsl("""
if (P.z < 870.0 || P.z > 1200.0)
{
	float2 q = (Uv - 0.5) * 2.0;
	float middle = max(abs(q.x), abs(q.y));
	float depth = 0.4 / max(middle, 0.4);
	float side = middle < 0.4 ? 0.10 : (abs(q.x) > abs(q.y) ? 0.30 : (q.y < 0.0 ? 0.14 : 0.45 + 1.5 * step(abs(q.x), 0.12 / depth * 0.4) * step(frac(1.0 / depth * 1.5), 0.6)));
	return float3(0.95, 0.86, 0.70) * side * lerp(1.0, 0.6, depth);
}
const float3 Size = float3(568.0, 420.0, 314.0);  // along the stand, away from the glass, up
float2 face = round(N.xy);  // exact, because it seeds the random numbers
bool end = face.x != 0.0;
float along = end ? P.y : P.x;
float cell = floor(along / Size.x - 0.125);
float3 at = float3(along - (cell + 0.125) * Size.x, 0.0, P.z - 866.0);
float3 ray = float3(end ? -Eye.y : -Eye.x, max(dot(Eye, N), 0.02), -Eye.z);
float3 onward = step(0.0, ray);
float3 reach = (onward * Size - at) / ((onward * 2.0 - 1.0) * max(abs(ray), 0.001));
float stop = min(reach.x, min(reach.y, reach.z));
bool flat = reach.z < min(reach.x, reach.y), back = reach.y < reach.x;
float3 hit = at + ray * stop;
float4 r = frac(sin((cell + face.x * 3.0 + face.y * 7.0) * float4(12.9898, 78.233, 39.425, 93.989)) * 43758.5);
float shade = 0.55;
if (flat) shade = ray.z > 0.0 ? 0.6 + 3.0 * step(abs(frac(hit.x / 142.0) - 0.5), 0.10) * step(abs(frac(hit.y / 140.0) - 0.5), 0.12) : 0.2;
else if (back) shade = 0.42 - 0.3 * step(abs(hit.x - 120.0 - 300.0 * r.y), 70.0) * step(abs(hit.z - 165.0), 38.0);
shade *= lerp(1.0, 0.55, hit.y / Size.y) * (0.6 + 0.4 * hit.z / Size.z);
// Guests by the window
float2 guest = (at + ray * (70.0 / ray.y)).xz;
float seat = floor(guest.x / 71.0);
float3 g = frac(sin((seat + cell * 8.0) * float3(17.31, 41.77, 67.13) + face.x) * 24634.6);
float2 q = float2(guest.x - (seat + 0.35 + 0.3 * g.x) * 71.0, guest.y - 28.0 * g.y + 20.0);
float body = min(length(q - float2(0.0, 162.0)) - 11.0, max(abs(q.x) - 21.0 + 7.0 * smoothstep(125.0, 146.0, q.y), q.y - 146.0));
if (g.z > 0.45 && guest.x > 0.0 && guest.x < Size.x) shade *= lerp(0.12, 1.0, saturate(body * 0.5));
float2 pane = float2(frac(along / 142.0) - 0.5, frac((P.z - 900.0) / 135.0));
float bar = smoothstep(0.02, 0.035, abs(pane.x)) * step(0.06, pane.y);
return lerp(float3(1.0, 0.66, 0.36), float3(1.0, 0.86, 0.68), r.z) * shade * bar * (r.x < 0.2 ? 0.10 : 0.6 + 0.6 * r.w);
""", F3, P=m.world(), N=m.node(unreal.MaterialExpressionVertexNormalWS), Eye=m.node(unreal.MaterialExpressionCameraVectorWS), Uv=m.uv(0))
    screen_light(m, room, 0.5)
    m.out(m.hlsl("return 0.03;", F3), P.MP_BASE_COLOR)
    m.out(0.12, P.MP_ROUGHNESS)
    return m.save()


def roof_light_material():
    m = Material("M_RoofLight")
    screen_light(m, m.hlsl("return float3(1.0, 0.95, 0.86);", F3), 4.0)
    return m.save()


def led_material(art):
    # Boards and the ribbon on the upper tier. Every side shows one advert at a time and rolls to the next.
    m = Material("M_Led")
    p = m.world()
    uv = m.hlsl("""
bool ribbon = P.z > 500.0;
float u = abs(N.x) > abs(N.y) ? -P.y * sign(N.x) : P.x * sign(N.y);
float height = ribbon ? 86.0 : 93.0, v = 1.0 - (P.z - (ribbon ? 1152.0 : 6.0)) / height;
float turn = T / 9.0 + (abs(N.x) > abs(N.y) ? 0.5 : 0.0) + (N.x + N.y > 0.0 ? 2.0 : 0.0) + (ribbon ? 3.0 : 0.0);
float roll = smoothstep(0.93, 1.0, frac(turn));
float row = v + roll;
row = fmod(floor(turn) + floor(row), 6.0) + clamp(frac(row), 0.02, 0.98);
return float2(u / (height * 14.0) + T * (ribbon ? 0.02 : 0.008), row / 8.0);
""", F2, P=p, N=m.node(unreal.MaterialExpressionVertexNormalWS), T=m.time())
    picture = m.sample(art, uv)
    lit = m.hlsl("""
float2 cell = frac(float2(P.x + P.y, P.z) / 1.6) - 0.5;
float near = saturate(1.0 - fwidth(P.z) / 0.8);
float frame = P.z > 500.0 ? 1.0 : step(6.0, P.z) * step(P.z, 99.0) * step(abs(N.z), 0.5);
return C * frame * lerp(1.0, 1.5 * saturate(1.3 - dot(cell, cell) * 5.0), near);
""", F3, C=picture, P=p, N=m.node(unreal.MaterialExpressionVertexNormalWS))
    screen_light(m, lit, 1.45)
    m.out(m.hlsl("return 0.02;", F3), P.MP_BASE_COLOR)
    m.out(0.4, P.MP_ROUGHNESS)
    return m.save()


def seat_material():
    m = Material("M_Seat")
    m.out(m.hlsl("return C * (0.8 + 0.4 * R);", F3, C=m.node(unreal.MaterialExpressionPerInstanceCustomData3Vector, data_index=0),
                 R=m.node(unreal.MaterialExpressionPerInstanceRandom)), P.MP_BASE_COLOR)
    m.out(0.45, P.MP_ROUGHNESS)
    return m.save()


def flag_material():
    # uv0.x runs from the pole to the free end, uv1.x is 1 on cloth. The bearer sweeps it from side to side.
    m = Material("M_Flag", two_sided=True, shading_model=unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE, max_world_position_offset_displacement=180.0)
    uv, cloth, r, t = m.uv(0), m.uv(1), m.node(unreal.MaterialExpressionPerInstanceRandom), m.time()
    rest = m.node(unreal.MaterialExpressionLocalPosition, included_offsets=unreal.PositionIncludedOffsets.EXCLUDE_OFFSETS,
                  local_origin=unreal.LocalPositionOrigin.INSTANCE)
    move = m.hlsl("""
float s, c;
sincos(0.35 * sin(T * (1.6 + R) + R * 40.0), s, c);
float3 q = P;
q.x += Cloth.x * 13.0 * Uv.x * sin(Uv.x * 7.0 - T * (6.0 + 2.0 * R) + R * 20.0 + Uv.y);
q.z -= Cloth.x * 16.0 * Uv.x * Uv.x;
return float3(q.x, q.y * c - q.z * s, q.y * s + q.z * c) - P;
""", F3, P=rest, Uv=uv, Cloth=cloth, T=t, R=r)
    world = m.node(unreal.MaterialExpressionTransform, transform_source_type=unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE,
                   transform_type=unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    m.wire(move, world)
    m.out(world, P.MP_WORLD_POSITION_OFFSET)
    cloth_color = m.hlsl("""
float style = frac(R * 7.31);
float stripe = style < 0.35 ? step(0.5, Uv.y) : (style < 0.65 ? step(0.5, frac(Uv.y * 2.5)) : step(abs(Uv.y - 0.5), 0.17) + step(abs(Uv.x - 0.35), 0.10));
return Cloth.x > 0.5 ? lerp(C, 0.72, saturate(stripe)) * (0.8 + 0.2 * sin(Uv.x * 7.0 - T * (6.0 + 2.0 * R) + R * 20.0 + Uv.y)) : 0.35;
""", F3, Uv=uv, Cloth=cloth, C=m.node(unreal.MaterialExpressionPerInstanceCustomData3Vector, data_index=0), T=t, R=r)
    m.out(cloth_color, P.MP_BASE_COLOR)
    m.out(m.hlsl("return C * 0.6;", F3, C=cloth_color), P.MP_SUBSURFACE_COLOR)  # light shines through
    m.out(0.8, P.MP_ROUGHNESS)
    return m.save()


def banner_material(art):
    # Cloth stirring in the draught, on ropes whose V is below zero.
    m = Material("M_Banner", two_sided=True, max_world_position_offset_displacement=12.0)
    at = m.uv(0)
    uv = m.hlsl("return float2(Uv.x, (Row + clamp(Uv.y, 0.02, 0.98)) / 8.0);", F2, Uv=at, Row=m.custom_data(0))
    m.out(m.hlsl("return Uv.y < 0.0 ? 0.45 : C * 0.75 * (0.88 + 0.12 * sin(Uv.x * 37.7 + 1.5 * sin(Uv.x * 11.0 + Uv.y * 2.0)));", F3, C=m.sample(art, uv), Uv=at), P.MP_BASE_COLOR)
    m.out(m.hlsl("return N * 5.0 * saturate(Uv.y) * sin(T * 1.7 + Uv.x * 9.0 + P.y * 0.01);", F3, N=m.node(unreal.MaterialExpressionVertexNormalWS),
                 Uv=at, T=m.time(), P=m.node(unreal.MaterialExpressionObjectPositionWS)), P.MP_WORLD_POSITION_OFFSET)
    m.out(0.85, P.MP_ROUGHNESS)
    return m.save()


def shelter_material():
    m = Material("M_Shelter", blend_mode=unreal.BlendMode.BLEND_TRANSLUCENT, two_sided=True, allow_front_layer_translucency=False,
                 translucency_lighting_mode=unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
    m.out(m.hlsl("return float3(0.30, 0.38, 0.42);", F3), P.MP_BASE_COLOR)
    m.out(0.2, P.MP_OPACITY)
    m.out(0.12, P.MP_ROUGHNESS)
    return m.save()


def screen_material():
    # Picture: the scoreboard drawn by StadiumStands.cpp.
    m = Material("M_Screen")
    picture = m.node(unreal.MaterialExpressionTextureSampleParameter2D, parameter_name="Picture",
                     texture=unreal.load_asset("/Engine/EngineResources/DefaultTexture"))
    m.wire(m.uv(0), picture, "UVs")
    screen_light(m, picture, 1.6)
    m.out(m.hlsl("return 0.01;", F3), P.MP_BASE_COLOR)
    m.out(0.3, P.MP_ROUGHNESS)
    return m.save()


def city_material():
    # Vertex colour: facade. Windows are lit here and there, and only matter once it gets dark.
    m = Material("M_City")
    color, p = m.node(unreal.MaterialExpressionVertexColor), m.world()
    m.out(m.hlsl("return C;", F3, C=color), P.MP_BASE_COLOR)
    window = m.hlsl("""
float2 g = float2((P.x * abs(N.y) + P.y * abs(N.x)) / 420.0, P.z / 360.0);
float2 cell = floor(g), f = frac(g);
float lit = step(0.66, frac(sin(dot(cell, float2(12.9898, 78.233)) + N.x * 5.0) * 43758.5));
float pane = step(0.25, f.x) * step(f.x, 0.75) * step(0.3, f.y) * step(f.y, 0.8);
return lerp(float3(1.0, 0.74, 0.42), float3(0.75, 0.88, 1.0), frac(cell.x * 0.37)) * lit * pane * A * step(abs(N.z), 0.5);
""", F3, P=p, N=m.node(unreal.MaterialExpressionVertexNormalWS), A=(color, "A"))
    screen_light(m, window, 0.22)
    m.out(0.8, P.MP_ROUGHNESS)
    return m.save()


def leaf_material():
    m = Material("M_Tree")
    m.out(m.hlsl("return C * (0.7 + 0.6 * R);", F3, C=m.node(unreal.MaterialExpressionVertexColor),
                 R=m.node(unreal.MaterialExpressionPerInstanceRandom)), P.MP_BASE_COLOR)
    m.out(0.9, P.MP_ROUGHNESS)
    return m.save()


# ---- Bowl --------------------------------------------------------------------------------------
# Stands are modelled as the north one: x runs along it, -y is away from the pitch, the front wall is at y = 0.

def straight(s, b, z):
    return (s, -b, z)


def corner(first, last):
    """An arc of the north-east corner between two bearings (from north to east). Its ends leave room for the
    tower, whose gap keeps the same width at any distance. s runs 0..1."""
    tower = math.atan2(TowerX - (FrontX - CornerRadius), TowerY - (FrontY - CornerRadius))

    def at(s, b, z):
        r = CornerRadius + b
        gap = math.asin(min(1.0, TowerGapHalf / r))
        a0 = tower + gap if first is None else first
        a1 = tower - gap if last is None else last
        t = a0 + (a1 - a0) * s
        return (r * math.sin(t), -r * math.cos(t), z)
    return at


def sheet(mesh, slot, at, s0, s1, n, lower, upper, up=False):
    """A strip along the stand between two (back, height) points, facing the pitch, or up."""
    for i in range(n):
        a, b = s0 + (s1 - s0) * i / n, s0 + (s1 - s0) * (i + 1) / n
        out = (0, 0, 1) if up else sub(at(a, lower[0] - 10, 0), at(a, lower[0], 0))
        if up == "down":
            out = (0, 0, -1)
        elif up == "back":
            out = sub(at(a, lower[0] + 10, 0), at(a, lower[0], 0))
        mesh.quad(slot, at(a, *lower), at(b, *lower), at(b, *upper), at(a, *upper), out)


def end_wall(mesh, at, s, side, rows, back, base, rise, floor):
    """Closes the open side of a tier."""
    out = sub(at(s, back, 0), at(s - side * 0.01, back, 0))
    mesh.tint = CONCRETE
    for r in range(rows):
        b, z = back + r * RowDepth, base + r * rise
        mesh.quad(BOWL, at(s, b, floor), at(s, b + RowDepth, floor), at(s, b + RowDepth, z), at(s, b, z), out)
    for r in range(0, rows, 2):
        b, z = back + r * RowDepth, base + r * rise
        mesh.tint = STEEL
        mesh.tube(BOWL, at(s, b, z), at(s, b, z + 100), 2.5, 4)
        if r + 2 < rows:
            mesh.tube(BOWL, at(s, b, z + 100), at(s, b + 2 * RowDepth, z + 2 * rise + 100), 2.5, 4)


def tier(mesh, at, half, sections, rows, back, base, rise, voms):
    """Steps, stairways and entrances of a straight tier."""
    width = 2 * half / sections
    aisles = [-half + width * k for k in range(1, sections)]
    doors = aisles[::2]
    for r in range(rows):
        b, z = back + r * RowDepth, base + r * rise
        cuts = [-half] + ([x + side * VomitoryHalf for x in doors for side in (-1, 1)] if r in voms else []) + [half]
        edges = sorted(cuts + [x + side * AisleHalf for x in aisles if not (r in voms and x in doors) for side in (-1, 1)])
        for a, c in zip(edges, edges[1:]):
            middle = (a + c) / 2
            if r in voms and any(abs(middle - x) < VomitoryHalf for x in doors):
                continue
            stairs = any(abs(middle - x) < AisleHalf for x in aisles)
            mesh.tint = STEP if stairs else UNDER
            sheet(mesh, BOWL, at, a, c, 1, (b, z), (b + RowDepth, z), up=True)
            mesh.tint = CONCRETE if stairs else UNDER
            if r:
                sheet(mesh, BOWL, at, a, c, 1, (b, z - rise), (b, z))
        for x in aisles:
            if r == rows - 1 or (x in doors and voms[0] - 1 <= r <= voms[-1]):
                continue
            mesh.tint = STEP
            edge = b + RowDepth / 2
            sheet(mesh, BOWL, at, x - AisleHalf, x + AisleHalf, 1, (edge, z), (edge, z + rise / 2))
            sheet(mesh, BOWL, at, x - AisleHalf, x + AisleHalf, 1, (edge, z + rise / 2), (b + RowDepth, z + rise / 2), up=True)
            mesh.tint = PAINT
            sheet(mesh, BOWL, at, x - AisleHalf, x + AisleHalf, 1, (edge - 0.5, z + rise / 2 + 0.5), (edge + 5, z + rise / 2 + 0.5), up=True)
            sheet(mesh, BOWL, at, x - AisleHalf, x + AisleHalf, 1, (b, z + 0.5), (b + 5, z + 0.5), up=True)
    for x in doors:
        floor, first, last = base + (voms[0] - 1) * rise, back + voms[0] * RowDepth, back + (voms[-1] + 1) * RowDepth
        top = base + (voms[-1] + 1) * rise
        a, c = x - VomitoryHalf, x + VomitoryHalf
        mesh.tint = STEP
        sheet(mesh, BOWL, at, a, c, 1, (first, floor), (last, floor), up=True)
        mesh.tint = WALL
        sheet(mesh, BOWL, at, a, c, 1, (last, floor), (last, top))
        sheet(mesh, SUITE, at, a + 30, c - 30, 1, (last - 1, floor), (last - 1, floor + 205))
        sheet(mesh, LAMP, at, a + 60, c - 60, 1, (last - 2, floor + 208), (last - 2, floor + 216))
        for s, side in ((a, 1), (c, -1)):
            mesh.tint = WALL
            for r in voms:
                b, z = back + r * RowDepth, base + r * rise
                mesh.quad(BOWL, at(s, b, floor), at(s, b + RowDepth, floor), at(s, b + RowDepth, z), at(s, b, z), (side, 0, 0))
            mesh.tint = STEEL
            mesh.tube(BOWL, at(s, first, floor + 100), at(s, last, top + 95), 2.5, 4)
            mesh.tube(BOWL, at(s, first, floor), at(s, first, floor + 100), 2.5, 4)
            mesh.tube(BOWL, at(s, last, top), at(s, last, top + 95), 2.5, 4)
        mesh.tube(BOWL, at(a, last, top + 95), at(c, last, top + 95), 2.5, 4)
        mesh.tube(BOWL, at(a, last, top + 50), at(c, last, top + 50), 2.0, 4)


def front_wall(mesh, at, s0, s1, n):
    mesh.tint = WALL
    sheet(mesh, BOWL, at, s0, s1, n, (-12, 0), (-12, LowerZ + 50))
    sheet(mesh, BOWL, at, s0, s1, n, (0, LowerZ), (0, LowerZ + 50), up="back")
    mesh.tint = STEEL
    sheet(mesh, BOWL, at, s0, s1, n, (-14, LowerZ + 50), (2, LowerZ + 50), up=True)


def stand(name, half, sections, slots):
    mesh = Mesh(*slots)
    at = straight
    width = 2 * half / sections
    front_wall(mesh, at, -half, half, 1)
    tier(mesh, at, half, sections, LowerRows, 0.0, LowerZ, LowerRise, LowerVoms)

    # Boxes behind the lower tier, under the overhang of the upper one.
    rear, floor = LowerRows * RowDepth, LowerZ + (LowerRows - 1) * LowerRise
    ceiling = UpperZ - 50
    sheet(mesh, SUITE, at, -half, half, 1, (rear, floor + 30), (rear, ceiling))
    mesh.tint = WALL
    sheet(mesh, BOWL, at, -half, half, 1, (rear, floor), (rear, floor + 30))
    mesh.tint = DECK
    sheet(mesh, BOWL, at, -half, half, 1, (UpperBack - 14, UpperZ - 100), (rear + 10, ceiling), up="down")

    # Upper tier: parapet with an advertising ribbon and a rail.
    mesh.tint = WHITE
    sheet(mesh, BOWL, at, -half, half, 1, (UpperBack - 14, UpperZ - 100), (UpperBack - 14, UpperZ + 45))
    sheet(mesh, BOWL, at, -half, half, 1, (UpperBack, UpperZ), (UpperBack, UpperZ + 45), up="back")
    sheet(mesh, BOWL, at, -half, half, 1, (UpperBack - 14, UpperZ + 45), (UpperBack, UpperZ + 45), up=True)
    sheet(mesh, LED, at, -half + 40, half - 40, 1, (UpperBack - 18, UpperZ - 78), (UpperBack - 18, UpperZ + 8))
    mesh.tint = STEEL
    mesh.tube(BOWL, at(-half, UpperBack - 6, UpperZ + 80), at(half, UpperBack - 6, UpperZ + 80), 3, 5)
    for i in range(sections * 4 + 1):
        s = -half + width * i / 4
        mesh.tube(BOWL, at(s, UpperBack - 6, UpperZ + 45), at(s, UpperBack - 6, UpperZ + 80), 2, 4)
    tier(mesh, at, half, sections, UpperRows, UpperBack, UpperZ, UpperRise, UpperVoms)

    # Rear wall, inside and out, and the ends of the upper deck.
    top, back = UpperZ + (UpperRows - 1) * UpperRise, UpperBack + UpperRows * RowDepth
    mesh.tint = WALL
    sheet(mesh, BOWL, at, -half, half, 1, (back, top), (back, RoofRearZ - 40))
    mesh.tint = DECK
    sheet(mesh, BOWL, at, -half, half, 1, (back + 40, -30), (back + 40, RoofRearZ), up="back")
    for s in (-half, half):
        end_wall(mesh, at, s, math.copysign(1, s), UpperRows, UpperBack, UpperZ, UpperRise, UpperZ - 70)
        out = (math.copysign(1, s), 0, 0)
        mesh.tint = WALL
        mesh.quad(BOWL, at(s, rear, -30), at(s, back + 40, -30), at(s, back + 40, UpperZ - 70), at(s, rear, UpperZ - 70), out)
        mesh.quad(BOWL, at(s, UpperBack - 14, UpperZ - 100), at(s, rear, ceiling), at(s, rear, UpperZ - 70), at(s, UpperBack - 14, UpperZ - 70), out)
        mesh.quad(BOWL, at(s, back, UpperZ - 70), at(s, back + 40, UpperZ - 70), at(s, back + 40, RoofRearZ), at(s, back, RoofRearZ), out)

    roof(mesh, at, half + 60, sections, width)
    mesh.save(name)


def roof(mesh, at, half, sections, width):
    slope = lambda b: RoofFrontZ + (RoofRearZ - RoofFrontZ) * (b - RoofFrontBack) / (RoofRearBack - RoofFrontBack)
    front, rear, clear = RoofFrontBack, RoofRearBack, RoofFrontBack + 500
    mesh.tint = WHITE
    sheet(mesh, BOWL, at, -half, half, 1, (front, slope(front) - 110), (front, slope(front) + 20))
    sheet(mesh, BOWL, at, -half, half, 1, (rear, slope(rear) - 60), (rear, slope(rear) + 20), up="back")
    for upward, drop in ((True, 0.0), ("down", 26.0)):
        mesh.tint = WHITE
        sheet(mesh, BOWL, at, -half, half, 1, (front, slope(front) - drop), (clear, slope(clear) - drop), up=upward)
        mesh.tint = DECK
        sheet(mesh, BOWL, at, -half, half, 1, (clear, slope(clear) - drop), (rear, slope(rear) - drop), up=upward)
    for s in (-half, half):
        mesh.tint = WHITE
        mesh.quad(BOWL, at(s, front, slope(front) - 110), at(s, rear, slope(rear) - 60), at(s, rear, slope(rear) + 20), at(s, front, slope(front) + 20),
                  (math.copysign(1, s), 0, 0))

    # Rib trusses, deeper towards the columns, tied together by purlins and a long truss near the front edge.
    mesh.tint = STEEL
    panels = [front + 60 + (rear - 160 - front) * i / 8 for i in range(9)]
    chord = lambda b: slope(b) - 60 - 170 * min(1.0, (b - front) / 1400)
    for k in range(sections + 1):
        s = -(half - 60) + width * k
        for i in range(8):
            a, b = panels[i], panels[i + 1]
            mesh.tube(BOWL, at(s, a, chord(a)), at(s, b, chord(b)), 9)
            middle = (a + b) / 2
            mesh.tube(BOWL, at(s, a, chord(a)), at(s, middle, slope(middle) - 30), 5, 5)
            mesh.tube(BOWL, at(s, middle, slope(middle) - 30), at(s, b, chord(b)), 5, 5)
        mesh.tube(BOWL, at(s, panels[8], -30), at(s, panels[8], slope(panels[8])), 24, 8)
        # Lights over the seats, in pairs along the rib.
        for b in (900.0, 1900.0):
            for side in (-1, 1):
                if abs(s + side * 90) < half - 60:
                    mesh.quad(LAMP, *[at(s + side * (90 + x), b + y, slope(b) - 42) for x, y in ((-14, -60), (14, -60), (14, 60), (-14, 60))], (0, 0, -1))
    for b in range(int(front) + 350, int(rear), 420):
        mesh.tube(BOWL, at(-half, b, slope(b) - 32), at(half, b, slope(b) - 32), 5, 4)
    bays = sections * 6
    for b, z in ((front + 420, slope(front) - 210), (front + 340, slope(front) - 45), (front + 500, slope(front) - 55)):
        mesh.tube(BOWL, at(-half, b, z), at(half, b, z), 8)
    for i in range(bays):
        s, step = -half + 2 * half * i / bays, 2 * half / bays
        for b, z in ((front + 340, slope(front) - 45), (front + 500, slope(front) - 55)):
            mesh.tube(BOWL, at(s, front + 420, slope(front) - 210), at(s + step / 2, b, z), 4, 4)
            mesh.tube(BOWL, at(s + step / 2, b, z), at(s + step, front + 420, slope(front) - 210), 4, 4)


def corners(name, slots):
    """Lower tier only: open to the city, with a gap for the floodlight tower."""
    mesh = Mesh(*slots)
    for at, gap_end, side in ((corner(0.0, None), 1.0, 1), (corner(None, math.pi / 2), 0.0, -1)):
        front_wall(mesh, at, 0.0, 1.0, 8)
        for r in range(LowerRows):
            b, z = r * RowDepth, LowerZ + r * LowerRise
            mesh.tint = UNDER
            sheet(mesh, BOWL, at, 0.0, 1.0, 12, (b, z), (b + RowDepth, z), up=True)
            mesh.tint = UNDER
            if r:
                sheet(mesh, BOWL, at, 0.0, 1.0, 12, (b, z - LowerRise), (b, z))
        end_wall(mesh, at, gap_end, side, LowerRows, 0.0, LowerZ, LowerRise, -30)
        rear, top = LowerRows * RowDepth, LowerZ + (LowerRows - 1) * LowerRise
        mesh.tint = WALL
        sheet(mesh, BOWL, at, 0.0, 1.0, 12, (rear, top), (rear, top + 120))
        sheet(mesh, BOWL, at, 0.0, 1.0, 12, (rear + 30, -30), (rear + 30, top + 120), up="back")
        mesh.tint = WHITE
        sheet(mesh, BOWL, at, 0.0, 1.0, 12, (rear, top + 120), (rear + 30, top + 120), up=True)
        for i in range(12):
            mesh.tint = STEEL
            mesh.tube(BOWL, at(i / 12, rear + 15, top + 170), at((i + 1) / 12, rear + 15, top + 170), 3, 5)
            mesh.tube(BOWL, at(i / 12, rear + 15, top + 120), at(i / 12, rear + 15, top + 170), 2.5, 4)
    mesh.save(name)


# ---- Things that repeat --------------------------------------------------------------------------

def seat(material):
    """Faces +x; the origin is on the floor below the middle of the pan."""
    mesh = Mesh(material)
    mesh.box(0, (-17, -21, 40), (21, 21, 45))
    lean = lambda p: (p[0] - (p[2] - 44) * 0.18, p[1], p[2])
    mesh.box(0, (-21, -21, 44), (-17, 21, 80), lean)
    mesh.box(0, (-20, -3, 0), (-14, 3, 42))
    mesh.save("SM_Seat")


def flag(material):
    mesh = Mesh(material)
    mesh.tube(0, (0, 0, 0), (0, 0, 330), 2.2, 6)
    points = [(0.0, 170.0 * i / 14, 205.0 + 120.0 * j / 6) for i in range(15) for j in range(7)]
    triangles = [t for i in range(14) for j in range(6) for q in [i * 7 + j] for t in ((q, q + 1, q + 8), (q, q + 8, q + 7))]
    mesh.add(0, points, [(1.0, 0.0, 0.0)] * len(points), triangles, uv0=[(p[1] / 170, (p[2] - 205) / 120) for p in points], uv1=[(1.0, 0.0)] * len(points))
    mesh.save("SM_Flag")


def banner(material):
    """Hangs from six ropes, facing +y. The cloth sags between them."""
    mesh = Mesh(material)
    wide, high, ropes, columns, rows = 900.0, 112.0, 5, 40, 4
    points, uvs = [], []
    for i in range(columns + 1):
        u = i / columns
        sag = math.sin(math.pi * (u * ropes % 1.0))
        for j in range(rows + 1):
            v = j / rows
            points.append((wide * (u - 0.5), (3.0 + 3.0 * v) * math.sin(u * 26.0 + v), -high * v - 7.0 * sag * (1.0 - 0.6 * v)))
            uvs.append((u, v))
    stride = rows + 1
    triangles = [t for i in range(columns) for j in range(rows) for q in [i * stride + j] for t in ((q, q + 1, q + stride + 1), (q, q + stride + 1, q + stride))]
    mesh.add(0, points, [(0.0, 1.0, 0.0)] * len(points), triangles, uv0=uvs)
    for k in range(ropes + 1):
        x = wide * (k / ropes - 0.5)
        mesh.quad(0, (x - 1.2, 0, -3), (x + 1.2, 0, -3), (x + 1.2, -3, 32), (x - 1.2, -3, 32), (0, 1, 0), ((0, -1),) * 4)
    mesh.save("SM_Banner")


def dugout(frame, glass):
    """Shelter for a team's bench, facing +y: clear panels on bent ribs, a solid skirt and a floor."""
    half, bays = 380.0, 6
    curve = [(-75, 0), (-75, 62), (-75, 110), (-68, 146), (-50, 176), (-22, 198), (14, 210), (72, 214)]
    solid, clear = Mesh(frame), Mesh(glass)
    solid.tint = STEEL
    for k in range(bays + 1):
        x = half * (2 * k / bays - 1)
        for a, b in zip(curve, curve[1:]):
            solid.tube(0, (x, *a), (x, *b), 3.2, 8)
    for y, z in (curve[-1], curve[1], curve[4]):
        solid.tube(0, (-half, y, z), (half, y, z), 3.2, 8)
    for x in (-half, half):
        solid.tube(0, (x, -75, 3), (x, 14, 3), 3.2, 8)
        solid.tube(0, (x, 14, 0), (x, 14, 210), 3.2, 8)
    solid.tint = NAVY
    solid.box(0, (-half, -76, 0), (half, -73, 62))
    solid.tint = WALL
    solid.box(0, (-half, -76, 0), (half, 30, 8))
    for a, b in zip(curve[1:], curve[2:]):
        clear.quad(0, (-half, *a), (half, *a), (half, *b), (-half, *b), (0, 80 - a[0], 60 - a[1]))
        if b[0] <= 14:
            for x in (-half, half):
                if a[0] != b[0]:
                    clear.quad(0, (x, a[0], 0), (x, b[0], 0), (x, *b), (x, *a), (x, 0, 0))
    solid.save("SM_Dugout")
    clear.save("SM_DugoutGlass", nanite=False)


def screen(material, frame):
    """Big screen on the edge of a roof, facing +y."""
    mesh = Mesh(material, frame)
    mesh.quad(0, (-560, 14, 315), (560, 14, 315), (560, 14, -315), (-560, 14, -315), (0, 1, 0), ((0, 0), (1, 0), (1, 1), (0, 1)))
    mesh.tint = DARK
    mesh.box(1, (-585, -30, -340), (585, 12, 340))
    mesh.save("SM_Screen")


def tree(material):
    mesh = Mesh(material)
    rng = random.Random(3)
    mesh.tint = (0.06, 0.045, 0.03, 1.0)
    mesh.tube(0, (0, 0, 0), (0, 0, 500), 22, 6)
    for x, y, z, size in ((0, 0, 820, 330), (170, 90, 640, 250), (-180, 60, 680, 260), (30, -190, 620, 250), (-40, 40, 1080, 220)):
        points, normals = [], []
        for i in range(9):
            for j in range(14):
                a, b = math.pi * i / 8, 2 * math.pi * j / 14
                n = (math.sin(a) * math.cos(b), math.sin(a) * math.sin(b), math.cos(a))
                r = size * (0.82 + 0.3 * rng.random())
                points.append((x + n[0] * r, y + n[1] * r, z + n[2] * r))
                normals.append(n)
        faces = [t for i in range(8) for j in range(14) for q, w in [(i * 14 + j, i * 14 + (j + 1) % 14)] for t in ((q, w, w + 14), (q, w + 14, q + 14))]
        mesh.add(0, points, normals, faces, colors=[(0.028, 0.05 + 0.02 * n[2], 0.016, 1.0) for n in normals])
    mesh.save("SM_Tree")


def city(material):
    mesh = Mesh(material)
    rng = random.Random(11)
    for i in range(230):
        a, r = 2 * math.pi * (i + rng.random()) / 230, rng.uniform(26000, 52000)
        w, d = rng.uniform(900, 2600), rng.uniform(900, 2600)
        h = rng.uniform(1800, 4200) * (1 + 1.6 * max(0.0, math.sin(a * 2 + 0.9)) ** 3 * rng.random()) * r / 36000
        shade = rng.uniform(0.10, 0.28)
        mesh.tint = (shade, shade * rng.uniform(0.92, 1.0), shade * rng.uniform(0.85, 1.05), 1.0)
        x, y = r * math.cos(a), r * math.sin(a)
        mesh.box(0, (x - w, y - d, -30), (x + w, y + d, h))
        if rng.random() < 0.35:
            mesh.box(0, (x - w * 0.6, y - d * 0.6, h), (x + w * 0.6, y + d * 0.6, h * 1.22))
    mesh.save("SM_City")


boards = texture("T_Boards", True)
bowl = [bowl_material(), suite_material(), roof_light_material(), led_material(boards)]
stand("SM_StandLong", FrontX - CornerRadius, int(SectionsLong), bowl)
stand("SM_StandShort", FrontY - CornerRadius, int(SectionsShort), bowl)
corners("SM_StandCorner", bowl)
seat(seat_material())
flag(flag_material())
banner(banner_material(boards))
dugout(bowl[0], shelter_material())
screen(screen_material(), bowl[0])
tree(leaf_material())
city(city_material())
