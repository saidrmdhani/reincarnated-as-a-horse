"""Builds the drops of /Game/Features/WaterWake from build/WaterWake. Tools/PineValley/stream.py makes Still.

Run it with Tools/WaterWake/rebuild.sh, or from the editor's Python console.
"""

import sys
from pathlib import Path

import unreal as u

project = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir()))
sys.path.insert(0, str(project / "Tools" / "Weather"))
import shading as sh  # noqa: E402

ROOT = "/Game/Features/WaterWake"
assets = u.EditorAssetLibrary
tools = u.AssetToolsHelpers.get_asset_tools()
P = sh.P


def fresh(name):
    path = f"{ROOT}/{name}"
    if assets.does_asset_exist(path):
        assets.delete_asset(path)
    return path


# A drop holds little water, so it is nearly clear: pale where it curves away and mirrors the sky,
# sea green through the middle, with the sun caught at the top.
fresh("Drop")
drop = tools.create_asset("Drop", ROOT, u.Material, u.MaterialFactoryNew())
drop.set_editor_property("used_with_instanced_static_meshes", True)
pins = sh.climate_pins(drop, -900, 400)
normal = sh.node(drop, u.MaterialExpressionVertexNormalWS, -900, 0)
view = sh.node(drop, u.MaterialExpressionCameraVectorWS, -900, 120)
look = sh.custom(drop, """
float rim = pow(1 - saturate(dot(normalize(N), V)), 1.4);
float top = saturate(N.z * .6 + .4);
float3 c = lerp(float3(.20, .56, .60), float3(.80, .95, .97), saturate(rim * .9 + top * .55));
return lerp(c, dot(c, .33).xxx, Air.x * .4);
""", {"N": normal, "V": view, "Air": pins["Air"]})
sh.wire(drop, look, P.MP_BASE_COLOR)
sh.wire(drop, sh.custom(drop, "return C * lerp(.03, .34 - .16 * Air.x, Sun.w);", {"C": look, "Air": pins["Air"], "Sun": pins["Sun"]}, y=200),
        P.MP_EMISSIVE_COLOR)
sh.wire(drop, sh.const(drop, 0.12, -300, 350), P.MP_ROUGHNESS)
sh.wire(drop, sh.const(drop, 0.7, -300, 420), P.MP_SPECULAR)
assert assets.save_loaded_asset(drop, False)

asset = fresh("Bead")
task = u.AssetImportTask()
task.filename = str(project / "build" / "WaterWake" / "Bead.fbx")
task.destination_path = ROOT
task.destination_name = "Bead"
task.automated = True
task.replace_existing = True
ui = u.FbxImportUI()
ui.import_materials = False
ui.import_textures = False
d = ui.static_mesh_import_data
d.set_editor_property("combine_meshes", True)
d.set_editor_property("auto_generate_collision", False)
d.set_editor_property("generate_lightmap_u_vs", False)
d.normal_import_method = u.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS
task.options = ui
tools.import_asset_tasks([task])
mesh = task.get_objects()[0]
mesh.set_material(0, drop)
assert assets.save_loaded_asset(mesh, False)
