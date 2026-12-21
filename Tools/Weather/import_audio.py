"""Import the Weather bank independently or as part of the complete asset build."""
from pathlib import Path
import unreal as u

ROOT = "/Game/Features/Weather"
project = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir()))
tools = u.AssetToolsHelpers.get_asset_tools()
assets = u.EditorAssetLibrary
# Field recordings (Tools/Weather/sounds.py). Beds loop.
sounds = ROOT + "/Sounds"
for wav in sorted((project / "build" / "Weather" / "Sounds").glob("*.wav")):
    if assets.does_asset_exist(sounds + "/" + wav.stem):
        assets.delete_asset(sounds + "/" + wav.stem)
    task = u.AssetImportTask()
    task.filename = str(wav)
    task.destination_path = sounds
    task.automated = True
    task.replace_existing = True
    tools.import_asset_tasks([task])
    wave = task.get_objects()[0]
    if wav.stem in ("Wind", "Rain", "Creek", "Rush"):
        wave.set_editor_property("looping", True)
    assert assets.save_loaded_asset(wave, False)
