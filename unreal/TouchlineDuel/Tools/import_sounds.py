"""Brings the waves of make_sounds.py into Content/Touchline/Sounds.

Run with:  python Tools/td.py script Tools/import_sounds.py"""
import glob
import os
import unreal

FOLDER = "/Game/Touchline/Sounds"
SOURCE = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "Intermediate", "Sounds")
LOOPS = ("S_Murmur", "S_Buzz", "S_SongCoral", "S_SongSky")
CROWD = LOOPS + ("S_Goal", "S_Ooh", "S_Groan", "S_Boo", "S_Applause") + tuple("S_Call%d" % i for i in range(5))

for path in sorted(glob.glob(os.path.join(SOURCE, "S_*.wav"))):
    name = os.path.splitext(os.path.basename(path))[0]
    task = unreal.AssetImportTask()
    task.filename, task.destination_path = path, FOLDER
    task.automated = task.replace_existing = True
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    sound = unreal.load_asset(FOLDER + "/" + name)
    sound.set_editor_property("looping", name in LOOPS)
    # Kept in memory whole: the first kick must not wait for the disk.
    sound.set_editor_property("loading_behavior", unreal.SoundWaveLoadingBehavior.FORCE_INLINE)
    if name in CROWD:
        sound.set_editor_property("compression_quality", 60)
    else:
        sound.set_sound_asset_compression_type(unreal.SoundAssetCompressionType.PCM)
    unreal.EditorAssetLibrary.save_asset(FOLDER + "/" + name)
    unreal.log("%s %.1f s" % (name, sound.get_editor_property("duration")))
