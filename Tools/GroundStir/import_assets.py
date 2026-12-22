"""Builds /Game/Features/GroundStir from build/GroundStir: the loose pieces and their two materials.

Run it with Tools/GroundStir/rebuild.sh, or from the editor's Python console.
"""

import sys
from pathlib import Path

import unreal as u

project = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir()))
sys.path.insert(0, str(project / "Tools" / "Weather"))
import shading as sh  # noqa: E402

ROOT = "/Game/Features/GroundStir"
assets = u.EditorAssetLibrary
tools = u.AssetToolsHelpers.get_asset_tools()
P = sh.P
FLOAT = u.CustomMaterialOutputType.CMOT_FLOAT1


def material(name, **props):
    path = f"{ROOT}/{name}"
    if assets.does_asset_exist(path):
        assets.delete_asset(path)
    mat = tools.create_asset(name, ROOT, u.Material, u.MaterialFactoryNew())
    for key, value in props.items():
        mat.set_editor_property(key, value)
    return mat


def data(mat, index):
    return sh.node(mat, u.MaterialExpressionPerInstanceCustomData, -900, 150 + 80 * index, data_index=index)


# Instance data 0 varies the shade. Data 1 paints a clod's turf: 0 bare soil, 1 grass, 2 snow.
litter = material("Litter", used_with_instanced_static_meshes=True)
paint = sh.node(litter, u.MaterialExpressionVertexColor, -900, 0)
pins = sh.climate_pins(litter, -900, 400)
look = sh.custom(litter, """
float3 c = C * (.82 + .36 * Shade);
c = lerp(c, lerp(float3(.13, .07, .035), c, saturate(Turf)), A);
c = lerp(c, float3(.78, .84, .93), saturate(Turf - 1));
float wet = Gr.x * saturate(N.z * .5 + .7);
Rough = lerp(.92, .45, wet);
return c * lerp(1, .52, wet);
""", {"C": paint, "A": (paint, "A"), "Shade": data(litter, 0), "Turf": data(litter, 1), "Gr": pins["Ground"],
      "N": sh.node(litter, u.MaterialExpressionVertexNormalWS, -900, 320)}, extra=[("Rough", FLOAT)])
sh.wire(litter, look, P.MP_BASE_COLOR)
sh.wire(litter, look, P.MP_ROUGHNESS, "Rough")
sh.wire(litter, sh.custom(litter, "return B * lerp(float3(.055, .07, .1), float3(.09, .1, .11), Air.x) * (.25 + .75 * Sun.w);",
                          {"B": look, "Air": pins["Air"], "Sun": pins["Sun"]}, y=250), P.MP_EMISSIVE_COLOR)
sh.wire(litter, sh.const(litter, 0.2, -300, 350), P.MP_SPECULAR)
assert assets.save_loaded_asset(litter, False)

# Instance data 0 is how thick the dust is now, data 1 turns it into powder snow.
# The mesh has smooth normals, so the cloud thins to nothing at its outline. Its facets only shade it.
billow = material("Billow", used_with_instanced_static_meshes=True, blend_mode=u.BlendMode.BLEND_TRANSLUCENT)
paint = sh.node(billow, u.MaterialExpressionVertexColor, -900, 0)
pins = sh.climate_pins(billow, -900, 500)
view = sh.node(billow, u.MaterialExpressionCameraVectorWS, -900, 420)
place = sh.node(billow, u.MaterialExpressionWorldPosition, -900, 340)
tone = sh.custom(billow, """
float3 facet = normalize(cross(ddx(P), ddy(P)));
facet *= sign(dot(facet, V));
return lerp(C, float3(.80, .86, .95), saturate(Powder)) * (.84 + .22 * facet.z);
""", {"C": paint, "Powder": data(billow, 1), "P": place, "V": view})
sh.wire(billow, tone, P.MP_BASE_COLOR)
# Light scatters through dust: it is never darker than the ground it came from, and it glows toward the sun.
sh.wire(billow, sh.custom(billow, """
float through = pow(saturate(dot(-V, normalize(Sun.xyz))), 3);
return B * (.24 + .5 * through * (1 - Air.x)) * (.15 + .85 * Sun.w);
""", {"B": tone, "V": view, "Sun": pins["Sun"], "Air": pins["Air"]}, y=250), P.MP_EMISSIVE_COLOR)
soft = sh.node(billow, u.MaterialExpressionDepthFade, -600, 700, fade_distance_default=26.0, opacity_default=1.0)
sh.wire(billow, sh.custom(billow, """
float deep = saturate(dot(normalize(N), V)); // how much dust the eye looks through here
float near = saturate((Depth - 60) / 160);
return deep * deep * (3 - 2 * deep) * Thick * Soft * near * .72;
""", {"N": sh.node(billow, u.MaterialExpressionVertexNormalWS, -900, 760), "V": view,
      "Thick": data(billow, 0), "Soft": soft, "Depth": sh.node(billow, u.MaterialExpressionPixelDepth, -900, 920)},
                          FLOAT, y=600), P.MP_OPACITY)
sh.wire(billow, sh.const(billow, 1.0, -300, 450), P.MP_ROUGHNESS)
assert assets.save_loaded_asset(billow, False)

for name in ["Cone", "Pebble", "Stick", "Leaf", "Clod", "Billow"]:
    asset = f"{ROOT}/{name}Mesh"
    if assets.does_asset_exist(asset):
        assets.delete_asset(asset)
    task = u.AssetImportTask()
    task.filename = str(project / "build" / "GroundStir" / (name + ".fbx"))
    task.destination_path = ROOT
    task.destination_name = name + "Mesh"
    task.automated = True
    task.replace_existing = True
    ui = u.FbxImportUI()
    ui.import_materials = False
    ui.import_textures = False
    d = ui.static_mesh_import_data
    d.set_editor_property("combine_meshes", True)
    d.set_editor_property("auto_generate_collision", False)
    d.set_editor_property("generate_lightmap_u_vs", False)
    d.set_editor_property("vertex_color_import_option", u.VertexColorImportOption.REPLACE)
    d.normal_import_method = u.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS
    task.options = ui
    tools.import_asset_tasks([task])
    mesh = task.get_objects()[0]
    mesh.set_material(0, billow if name == "Billow" else litter)
    assert assets.save_loaded_asset(mesh, False)
