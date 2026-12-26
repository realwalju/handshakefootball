"""Builds Content/Characters/Motion/FootballMotion from Epic's Game Animation Sample.

  python Tools/td.py script Tools/import_animations.py

Copies the mannequin if it is missing, brings in the clips listed below one folder at a time, bakes them into
one compact motion library (see MotionLibrary.h) and removes the copies again. Nothing here is committed:
Content/Characters is ignored by git because the sample may not be passed on.
"""
import glob, os, shutil
import unreal

SAMPLE = os.environ.get("TD_SAMPLE", r"D:\Epic Games\GameAnimationSample\Content")
CONTENT = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_content_dir())
MANNEQUIN = "Characters/UEFN_Mannequin"
BOTH_FEET = ("Lfoot", "Rfoot")
ALL_WAYS = ("F", "FL", "FR", "LL", "RL", "BL", "BR", "B", "LR_offset", "RR_offset")


def clips():
    """The relaxed set covers walking to a fast jog; the neutral set supplies the flat-out sprint."""
    names = ["M_Relaxed_Stand_Idle_Loop", "M_Neutral_Stand_Idle_Loop"]
    names += [f"M_Relaxed_Stand_Turn_{a}_{s}" for a in ("045", "090", "135", "180") for s in "LR"]
    for gait in ("Walk", "Run"):
        names += [f"M_Relaxed_{gait}_Loop_{way}" for way in ALL_WAYS]
        names += [f"M_Relaxed_{gait}_{what}_{way}_{foot}" for what in ("Start", "Stop") for way in ("F", "B", "LL", "RL") for foot in BOTH_FEET]
        names += [f"M_Relaxed_{gait}_Reface_{what}_{a}_{s}_{foot}" for what in ("Start", "Stop") for a in ("090", "180") for s in "LR" for foot in BOTH_FEET]
        names += [f"M_Relaxed_{gait}_Pivot_{way}_{foot}" for way in ("F_B", "B_F", "LL_RL", "RL_LL") for foot in BOTH_FEET]
    names += [f"M_Relaxed_Walk_Turn_{a}_{s}_{foot}" for a in ("090", "180") for s in "LR" for foot in BOTH_FEET]
    names += [f"M_Relaxed_Run_Turn_{s}_{a}_{foot}" for a in ("090", "180") for s in "LR" for foot in BOTH_FEET]
    names += [f"M_Relaxed_Run_Spin_{way}_{foot}" for way in ("F_B_L", "F_B_R", "B_F_L", "B_F_R", "F_LL", "F_RL", "LL_F", "RL_F") for foot in BOTH_FEET]
    names += [f"M_Relaxed_Transition_{a}_to_{b}_{foot}" for a, b in (("Walk", "Run"), ("Run", "Walk"), ("Run", "Sprint"), ("Sprint", "Run"), ("Walk", "Sprint"), ("Sprint", "Walk")) for foot in BOTH_FEET]
    names += ["M_Relaxed_Sprint_Loop_F", "M_Neutral_Sprint_Loop_F"]
    names += [f"M_{style}_Sprint_{what}_F_{foot}" for style in ("Relaxed", "Neutral") for what in ("Start", "Stop") for foot in BOTH_FEET]
    names += [f"M_Relaxed_Sprint_Turn_{a}_{s}_{foot}" for a in ("090", "180") for s in "LR" for foot in BOTH_FEET]
    names += [f"M_Neutral_Sprint_Turn_{s}_{a}_{foot}" for a in ("090", "180") for s in "LR" for foot in BOTH_FEET]
    names += [f"M_Relaxed_Sprint_Reface_Start_{a}_{s}" for a in ("090", "180") for s in "LR"]
    names += [f"M_Neutral_Sprint_Reface_Start_F_{s}_{a}" for a in ("090", "180") for s in "LR"]
    # Slides, falls and getting up again.
    names += ["M_Relaxed_Slide_FootOut_Loop", "M_Relaxed_Slide_KneesOut_Loop", "M_Relaxed_Slide_KneesOut_Out_Idle_Stand"]
    names += [f"M_Relaxed_Slide_{way}_Into_Sprint_{foot}" for way in ("FootOut", "KneesOut") for foot in BOTH_FEET]
    names += [f"M_Relaxed_Slide_FootOut_Out_{way}" for way in ("Idle_Stand", "Moving_Run", "Moving_Sprint")]
    names += [f"M_ragdoll_getup_{to}_{side}" for to in ("stand", "run") for side in "BFLR"]
    names += [f"M_relaxed_ragdoll_shove_stand_{side}_V" for side in "BFLR"]
    names += [f"M_relaxed_ragdoll_tackle_run_{side}_{foot}_V" for side in "BFLR" for foot in BOTH_FEET]
    return names


def copy(source):
    """Copies a sample file to the same place in this project. Returns its path if it was not here already."""
    target = os.path.join(CONTENT, os.path.relpath(source, SAMPLE))
    if os.path.exists(target):
        return None
    os.makedirs(os.path.dirname(target), exist_ok=True)
    shutil.copy2(source, target)
    return target


def package(source):
    return "/Game/" + os.path.relpath(source, SAMPLE).replace("\\", "/")[:-len(".uasset")]


def main():
    if not os.path.isdir(SAMPLE):
        raise SystemExit(f"Game Animation Sample not found in {SAMPLE}; set TD_SAMPLE to its Content folder")
    for part in ("Meshes/SK_UEFN_Mannequin", "Meshes/SKM_UEFN_Mannequin", "Meshes/Character_LodSettings", "Rigs/PA_UEFN_Mannequin",
                 "Materials/MI_UEFN_Mannequin_CMC", "Materials/M_UEFN_Mannequin", "Materials/M_UEFN_Mannequin_Masked_Bicolor",
                 "Textures/T_UEFN_Mannequin_D", "Textures/T_UEFN_Mannequin_N", "Textures/T_UEFN_Mannequin_Mask_Bicolor"):
        copy(os.path.join(SAMPLE, MANNEQUIN, part + ".uasset"))

    found = {os.path.basename(f)[:-len(".uasset")]: f for f in glob.glob(os.path.join(SAMPLE, MANNEQUIN, "Animations", "**", "*.uasset"), recursive=True)}
    wanted = clips()
    missing = [n for n in wanted if n not in found]
    if missing:
        raise SystemExit("not in the sample: " + ", ".join(missing))

    sequences = []
    borrowed = [f for f in (copy(found[n]) for n in wanted) if f]
    try:
        unreal.AssetRegistryHelpers.get_asset_registry().scan_paths_synchronous(["/Game/Characters"], True)
        sequences = [unreal.load_asset(package(found[n])) for n in wanted]
        path = "/Game/Characters/Motion/FootballMotion"
        library = unreal.load_asset(path) if unreal.EditorAssetLibrary.does_asset_exist(path) else None
        if not library:
            library = unreal.AssetToolsHelpers.get_asset_tools().create_asset("FootballMotion", "/Game/Characters/Motion", unreal.MotionLibrary, unreal.DataAssetFactory())
        if not library.bake(sequences):
            raise SystemExit("baking failed")
        unreal.EditorAssetLibrary.save_loaded_asset(library, False)
        unreal.log(f"baked {len(sequences)} clips into {path}")
    finally:
        # The editor keeps the files of loaded clips open.
        packages = [s.get_outermost() for s in sequences if s]
        sequences.clear()
        unreal.EditorLoadingAndSavingUtils.unload_packages(packages)
        for f in borrowed:
            os.remove(f)


main()
