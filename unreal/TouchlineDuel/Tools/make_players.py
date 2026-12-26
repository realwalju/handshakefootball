"""Builds the footballers from the installed Game Animation Sample and the engine's MetaHuman plugin.

Run with:  python Tools/td.py script Tools/make_players.py --rendering
Everything made here derives from Epic's content, so it goes to Content/Characters/Players, which git ignores.
The heavy work happens in Tools/players, in a Python process of its own that needs numpy and Pillow.
Set MAKE_PLAYERS to some of the STEPS below to repeat only those."""
import array
import json
import os
import shutil
import subprocess
import sys
import unreal

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from players import materials as look
CONTENT = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_content_dir())
WORK = os.path.join(os.path.dirname(os.path.dirname(CONTENT)), "Intermediate", "Players")
ENGINE = unreal.Paths.convert_relative_path_to_full(unreal.Paths.engine_dir())
SAMPLE = os.environ.get("GAME_ANIMATION_SAMPLE") or os.path.join(ENGINE, "..", "..", "GameAnimationSample")
METAHUMANS = os.path.join(SAMPLE, "Content", "MetaHumans")
CREATOR = os.path.join(ENGINE, "Plugins", "MetaHuman", "MetaHumanCharacter", "Content")
FOLDER = "/Game/Characters/Players"
MANNEQUIN = "/Game/Characters/UEFN_Mannequin/Meshes/SKM_UEFN_Mannequin"

STEPS = os.environ.get("MAKE_PLAYERS", "dump kit paint people textures materials meshes").split()

# Source meshes with the levels of detail to read, and source textures, each with its folder.
KELLAN, COMMON = METAHUMANS + "/Kellan", METAHUMANS + "/Common"
MESHES = {
    "m_med_nrw_body_mocap": (COMMON + "/Common/Mocap", [0]),
    "SKM_Face": (CREATOR + "/Face", [0, 2, 3, 4, 5]),
    "Kellan_FaceMesh": (KELLAN + "/Face", [0]),
}
TEXTURES = {
    "T_HeadLOD1_BaseColor": KELLAN + "/Face/Textures",
    "T_HeadLOD1_Normal": KELLAN + "/Face/Textures",
    "T_HeadLOD3_Specular": KELLAN + "/Face/Textures",
    "T_Body_BaseColor": KELLAN + "/Body/Textures",
    "T_Body_Normal": KELLAN + "/Body/Textures",
    "T_Body_Specular": KELLAN + "/Body/Textures",
    "T_SkinMicroNormal": CREATOR + "/Textures",
    "T_Iris001_01_D": CREATOR + "/Lookdev_UHM/Eye/Textures",
    "T_EyeSclera_D": CREATOR + "/Lookdev_UHM/Eye/Textures",
    "T_Eyelashes_S_Fine_Coverage": CREATOR + "/Textures/Eyelashes",
}

assets = unreal.GeometryScript_AssetUtils
queries = unreal.GeometryScript_MeshQueries
lists = unreal.GeometryScript_List
weights = unreal.GeometryScript_BoneWeights
library = unreal.EditorAssetLibrary


def fetch():
    """Copies the source assets into the project, where the editor can load them."""
    folder = os.path.join(CONTENT, "Characters", "Players", "Source")
    os.makedirs(folder, exist_ok=True)
    for name, place in [(n, p) for n, (p, _) in MESHES.items()] + list(TEXTURES.items()):
        target = os.path.join(folder, name + ".uasset")
        if not os.path.exists(target):
            shutil.copyfile(os.path.join(place, name + ".uasset"), target)
    unreal.AssetRegistryHelpers.get_asset_registry().scan_paths_synchronous([FOLDER + "/Source"], True)


def write(name, header, **arrays):
    """Stores arrays as raw numbers with a small description next to them."""
    header["arrays"] = {}
    with open(os.path.join(WORK, name + ".bin"), "wb") as out:
        for key, (kind, values) in arrays.items():
            header["arrays"][key] = [kind, len(values), out.tell()]
            array.array(kind, values).tofile(out)
    with open(os.path.join(WORK, name + ".json"), "w") as out:
        json.dump(header, out)


def dump_mesh(name, path, lod):
    asset, mesh = unreal.load_asset(path), unreal.DynamicMesh()
    level = unreal.GeometryScriptMeshReadLOD()
    level.lod_index = lod
    assets.copy_mesh_from_skeletal_mesh(asset, mesh, unreal.GeometryScriptCopyMeshFromAssetOptions(), level)
    points = lists.convert_vector_list_to_array(queries.get_all_vertex_positions(mesh, False)[1])
    triangles = lists.convert_triangle_list_to_array(queries.get_all_triangle_indices(mesh, False)[1])
    uvs, slots = [], []
    for i in range(len(triangles)):
        for corner in queries.get_triangle_u_vs(mesh, 0, i)[:3]:
            uvs += (corner.x, corner.y)
        slots.append(unreal.GeometryScript_Materials.get_triangle_material_id(mesh, i)[0])
    owner, bone, share = [], [], []
    for i in range(len(points)):
        for w in weights.get_vertex_bone_weights(mesh, i)[1]:
            owner.append(i)
            bone.append(w.bone_index)
            share.append(w.weight)
    bones = weights.get_all_bones_info(mesh)[1]
    frames = []
    for b in bones:
        m = b.world_transform.to_matrix()
        frames += [getattr(plane, c) for plane in (m.x_plane, m.y_plane, m.z_plane, m.w_plane) for c in "xyzw"]
    write("%s_%d" % (name, lod), {"bones": [str(b.name) for b in bones], "parents": [b.parent_index for b in bones],
                                  "slots": [str(m.material_slot_name) for m in asset.materials]},
          points=("f", [c for p in points for c in (p.x, p.y, p.z)]), triangles=("i", [c for t in triangles for c in (t.x, t.y, t.z)]),
          uvs=("f", uvs), slot=("i", slots), owner=("i", owner), bone=("i", bone), share=("f", share), frames=("d", frames))


def dump_texture(name):
    task = unreal.AssetExportTask()
    task.object = unreal.load_asset(FOLDER + "/Source/" + name)
    task.filename = os.path.join(WORK, name + ".png")
    task.automated, task.prompt, task.replace_identical = True, False, True
    task.exporter = unreal.TextureExporterPNG()
    unreal.Exporter.run_asset_export_task(task)


def dump():
    fetch()
    os.makedirs(WORK, exist_ok=True)
    dump_mesh("mannequin", MANNEQUIN, 0)
    for name, (_, lods) in MESHES.items():
        for lod in lods:
            dump_mesh(name, FOLDER + "/Source/" + name, lod)
    for name in TEXTURES:
        dump_texture(name)


def read(name):
    """The header and arrays that Tools/players wrote."""
    with open(os.path.join(WORK, name + ".json")) as file:
        header = json.load(file)
    out = {}
    with open(os.path.join(WORK, name + ".bin"), "rb") as file:
        for key, (kind, count, start) in header["arrays"].items():
            file.seek(start)
            out[key] = array.array(kind)
            out[key].fromfile(file, count)
    return header, out


def triples(values, cls):
    return [cls(*values[i:i + 3]) for i in range(0, len(values), 3)]


def pairs(values):
    return [unreal.Vector2D(values[i], values[i + 1]) for i in range(0, len(values), 2)]


def build_mesh(sections, skeleton_mesh):
    """One level of detail as a dynamic mesh on the game's skeleton. Returns it with its material slots."""
    mesh, slots, first = unreal.DynamicMesh(), [], 0
    parts = [read(name) for name in sections]
    for header, a in parts:
        if header["slot"] not in slots:
            slots.append(header["slot"])
        buffers = unreal.GeometryScriptSimpleMeshBuffers()
        buffers.vertices = triples(a["points"], unreal.Vector)
        buffers.normals = triples(a["normals"], unreal.Vector)
        buffers.uv0 = pairs(a["uvs"])
        buffers.uv1 = pairs(a.get("extra", [0.0] * len(a["uvs"])))
        buffers.triangles = triples(a["triangles"], unreal.IntVector)
        unreal.GeometryScript_MeshEdits.append_buffers_to_mesh(mesh, buffers, slots.index(header["slot"]))
    weights.copy_bones_from_mesh(skeleton_mesh, mesh)
    weights.mesh_create_bone_weights(mesh, True)
    profile = unreal.GeometryScriptBoneWeightProfile()
    for header, a in parts:
        points = len(a["points"]) // 3
        count = len(a["bone"]) // points
        for v in range(points):
            entries = []
            for k in range(v * count, v * count + count):
                if a["share"][k] > 0:
                    w = unreal.GeometryScriptBoneWeight()
                    w.bone_index, w.weight = a["bone"][k], a["share"][k]
                    entries.append(w)
            weights.set_vertex_bone_weights(mesh, first + v, entries, profile)
        first += points
    return mesh, slots


def make_mesh(name, lods, skeleton_mesh, skeleton, materials):
    path = FOLDER + "/" + name
    if library.does_asset_exist(path):
        library.delete_asset(path)
    options = unreal.GeometryScriptCreateNewSkeletalMeshAssetOptions()
    options.enable_recompute_tangents = True
    built = [build_mesh(lod, skeleton_mesh) for lod in lods]
    options.materials = {slot: materials.get(slot) for slot in built[0][1]}
    asset = unreal.GeometryScript_NewAssetUtils.create_new_skeletal_mesh_asset_from_mesh_lods([mesh for mesh, _ in built], skeleton, path, options)
    unreal.log("mesh %s -> %s" % (name, asset))
    library.save_asset(path)


def import_texture(name, kind):
    """Brings a painted PNG in as a texture. kind is the engine's name for how it is compressed."""
    task = unreal.AssetImportTask()
    task.filename, task.destination_path = os.path.join(WORK, name + ".png"), FOLDER
    task.automated = task.replace_existing = task.save = True
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset(FOLDER + "/" + name)
    texture.set_editor_property("srgb", kind == "DEFAULT")
    texture.set_editor_property("compression_settings", getattr(unreal.TextureCompressionSettings, "TC_" + kind))
    library.save_asset(FOLDER + "/" + name)


def main():
    if "dump" in STEPS:
        dump()
    build = [step for step in STEPS if step in ("kit", "paint", "people")]
    if build:
        subprocess.run(["python", "-m", "players", WORK, ENGINE] + build, cwd=HERE, check=True)
    with open(os.path.join(WORK, "players.json")) as file:
        plan = json.load(file)
    if "textures" in STEPS:
        for name, kind in plan["textures"].items():
            import_texture(name, kind)
    if "materials" in STEPS:
        look.build(FOLDER, {name: unreal.load_asset(FOLDER + "/" + name) for name in plan["textures"]}, plan["looks"])
    if "meshes" in STEPS:
        base = unreal.load_asset(MANNEQUIN)
        skeleton_mesh = unreal.DynamicMesh()
        assets.copy_mesh_from_skeletal_mesh(base, skeleton_mesh, unreal.GeometryScriptCopyMeshFromAssetOptions(), unreal.GeometryScriptMeshReadLOD())
        for name, lods in plan["meshes"].items():
            number = name[-2:]
            make_mesh(name, lods, skeleton_mesh, base.skeleton, look.of_player(FOLDER, number, plan["looks"][number]))


main()
