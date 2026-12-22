"""Builds /Game/Features/MeadowLife from build/MeadowLife: the creatures' parts, their paint and their wingbeats.

Run it with Tools/MeadowLife/rebuild.sh, or from the editor's Python console.
"""

import sys
from pathlib import Path

import unreal as u

project = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir()))
sys.path.insert(0, str(project / "Tools" / "Weather"))
import shading as sh  # noqa: E402

ROOT = "/Game/Features/MeadowLife"
assets = u.EditorAssetLibrary
tools = u.AssetToolsHelpers.get_asset_tools()
P = sh.P
FLOAT = u.CustomMaterialOutputType.CMOT_FLOAT1

# Coat, belly, cap and wing, in the order MeadowLife.cpp numbers its palettes.
PALETTES = [
    "8f6a55 dba488 71869b 2f2a2a",  # chaffinch
    "93713f e8c64f ecd15a 4a3a2a",  # yellowhammer
    "8b959c f1f2ee 26262b 33343a",  # wagtail
    "b39470 efe6d2 8a6540 2c211c",  # hare
    "e8892e e8892e 4a2a1c 2b1c16",  # orange, blue and lemon butterflies
    "6fa2e6 6fa2e6 3a4a7a 20263a",
    "f3e48a f3e48a e8d468 e08a3a",
]


def tone(code):
    # The paint grade of the other generators (Tools/GroundStir/model.py), over the parts' mid grey.
    return "float3(%s)" % ", ".join("%.4f" % ((int(code[i:i + 2], 16) / 255) ** 1.42 / 0.5 ** 1.42) for i in (0, 2, 4))


tones = [tone(code) for palette in PALETTES for code in palette.split()]

path = f"{ROOT}/Creature"
if assets.does_asset_exist(path):
    assets.delete_asset(path)
mat = tools.create_asset("Creature", ROOT, u.Material, u.MaterialFactoryNew())
mat.set_editor_property("used_with_instanced_static_meshes", True)
paint = sh.node(mat, u.MaterialExpressionVertexColor, -900, 0)
pins = sh.climate_pins(mat, -900, 400)
data = [sh.node(mat, u.MaterialExpressionPerInstanceCustomData, -900, 150 + 80 * i, data_index=i) for i in range(3)]
look = sh.custom(mat, f"""
static const float3 Tones[{len(tones)}] = {{ {", ".join(tones)} }};
int zone = (int)round(A * 4);
float3 c = C;
if (zone > 0)
{{
    c = Tones[clamp((int)round(Kind) * 4 + zone - 1, 0, {len(tones) - 1})] * C.r;
    // A hare turns white for the snow, all but the tips of its ears.
    c = lerp(c, float3(.80, .82, .86) * (.7 + .3 * C.r / .374), zone < 4 ? White : 0);
}}
return saturate(c * (.88 + .24 * Shade)) * lerp(1, .8, Gr.x * saturate(N.z));
""", {"C": paint, "A": (paint, "A"), "Shade": data[0], "Kind": data[1], "White": data[2], "Gr": pins["Ground"],
      "N": sh.node(mat, u.MaterialExpressionVertexNormalWS, -900, 320)})
sh.wire(mat, look, P.MP_BASE_COLOR)
sh.wire(mat, sh.custom(mat, "return B * lerp(float3(.055, .07, .1), float3(.09, .1, .11), Air.x) * (.25 + .75 * Sun.w);",
                       {"B": look, "Air": pins["Air"], "Sun": pins["Sun"]}, y=250), P.MP_EMISSIVE_COLOR)
sh.wire(mat, sh.const(mat, 0.85, -300, 450), P.MP_ROUGHNESS)
sh.wire(mat, sh.const(mat, 0.2, -300, 350), P.MP_SPECULAR)
assert assets.save_loaded_asset(mat, False)


def bring(file, name, options=None):
    asset = f"{ROOT}/{name}"
    if assets.does_asset_exist(asset):
        assets.delete_asset(asset)
    task = u.AssetImportTask()
    task.filename = str(file)
    task.destination_path = ROOT
    task.destination_name = name
    task.automated = True
    task.replace_existing = True
    if options:
        task.options = options
    tools.import_asset_tasks([task])
    return task.get_objects()[0]


for file in sorted((project / "build" / "MeadowLife").glob("*.fbx")):
    ui = u.FbxImportUI()
    ui.import_materials = False
    ui.import_textures = False
    d = ui.static_mesh_import_data
    d.set_editor_property("combine_meshes", True)
    d.set_editor_property("auto_generate_collision", False)
    d.set_editor_property("generate_lightmap_u_vs", False)
    d.set_editor_property("vertex_color_import_option", u.VertexColorImportOption.REPLACE)
    d.normal_import_method = u.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS
    mesh = bring(file, file.stem + "Mesh", ui)
    mesh.set_material(0, mat)
    assert assets.save_loaded_asset(mesh, False)
for file in sorted((project / "build" / "MeadowLife").glob("*.wav")):
    assert assets.save_loaded_asset(bring(file, file.stem), False)
