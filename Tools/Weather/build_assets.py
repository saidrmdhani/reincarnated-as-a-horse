"""Create the Weather slice's Unreal assets. Run after Tools/Weather/model.py, editor closed:

"${UE_ROOT:-$HOME/.local/opt/UnrealEngine-5.9.0}/Engine/Binaries/Linux/UnrealEditor-Cmd" \
  "$PWD/ReincarnatedAsAHorse.uproject" -run=pythonscript -script="$PWD/Tools/Weather/build_assets.py" \
  -nullrhi -unattended -nosound -ini:Engine:[ConsoleVariables]:Interchange.FeatureFlags.Import.FBX=False

Climate (parameter collection), CloudShade (sun light function), RainFall and SnowFall (camera
lattice precipitation), HoofMark (print material) and the Precipitation and Hoofprint meshes.
"""

import sys
from pathlib import Path

import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
import shading as sh  # noqa: E402

ROOT = sh.ROOT
tools = u.AssetToolsHelpers.get_asset_tools()
assets = u.EditorAssetLibrary
P = sh.P
project = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir()))


def fresh(name, cls=u.Material, factory=None):
    path = ROOT + "/" + name
    if assets.does_asset_exist(path):
        assets.delete_asset(path)
    return tools.create_asset(name, ROOT, cls, factory or u.MaterialFactoryNew())


def material(name, **props):
    mat = fresh(name)
    for key, value in props.items():
        mat.set_editor_property(key, value)
    return mat


def save(asset):
    assert assets.save_loaded_asset(asset, False), asset


sh.climate(fresh=True)

# Broad cloud shade on the sun. Patches drift with the wind and sit on a layer 60 m up, so they
# slide across slopes the way real cloud shadows do. Coverage follows the Climate cloud channel.
shade = material("CloudShade", material_domain=u.MaterialDomain.MD_LIGHT_FUNCTION)
pins = sh.climate_pins(shade, -900, 0)
pins["P"] = sh.node(shade, u.MaterialExpressionWorldPosition, -900, -200)
sh.wire(shade, sh.custom(shade, sh.LIB + """
float2 dir = Wind.xy;
float3 toSun = normalize(Sun.xyz + float3(0, 0, 1e-3));
float2 onLayer = P.xy + toSun.xy / max(toSun.z, 0.2) * max(6000 - P.z, 0);
float2 q = onLayer * 0.00011 - dir * Wind.w * 0.045;
float n = L.F(q) * 0.8 + L.N(q * 3.1 + 9.0) * 0.2;
float cover = Air.x;
// Clear skies keep a few rare drifting patches; broken cloud shades about half the valley.
float threshold = lerp(0.86, 0.3, saturate(cover * 1.15));
float inside = smoothstep(threshold - 0.08, threshold + 0.1, n);
return lerp(1.0, 0.3, inside).xxx;
""", {"P": pins["P"], "Wind": pins["Wind"], "Sun": pins["Sun"], "Air": pins["Air"]}), P.MP_EMISSIVE_COLOR)
save(shade)

# Precipitation: each quad is one streak or flake. Its pivot, phase and corner come from the UVs.
FALL = sh.LIB + """
float3 S = float3(2400, 2400, 1600);
float3 pivot = (float3(UV1, UV2.x) - 0.5) * S;
float phase = UV2.y;
float amount = SNOW > 0.5 ? Air.z : Air.y;
float shown = step(phase, amount * 1.02);
float2 wind = Wind.xy * Wind.z;
float speed = SNOW > 0.5 ? 120.0 : 1050.0;
float3 vel = float3(wind * (SNOW > 0.5 ? 140.0 : 260.0), -speed);
float t = Time + phase * 37.0;
float3 p = pivot + vel * t;
if (SNOW > 0.5) p.xy += float2(sin(t * 1.3 + phase * 40), cos(t * 1.1 + phase * 23)) * 35.0;
float3 rel = p - Cam;
rel = (frac(rel / S + 0.5) - 0.5) * S;
float3 centre = Cam + rel;
float3 axis = normalize(vel);
float3 view = normalize(rel + 1e-3);
float3 side = normalize(cross(axis, view) + 1e-4);
// Fade toward the edges of the lattice and right at the lens so nothing pops or smears the view.
float fade = saturate((S.x * 0.5 - length(rel.xy)) / 500.0) * saturate((S.z * 0.5 - abs(rel.z)) / 300.0)
           * saturate((length(rel) - 90.0) / 140.0) * shown;
float width = (SNOW > 0.5 ? 3.2 : 0.55 + 0.35 * Air2.y) * fade;
float len = SNOW > 0.5 ? 3.2 : 38.0 + 30.0 * Air2.y;
float3 up = SNOW > 0.5 ? normalize(cross(view, side)) : axis;
float3 pos = centre + side * UV0.x * width + up * (UV0.y - 0.5) * len * fade;
return pos - WP;
"""
for name, snow in [("RainFall", 0.0), ("SnowFall", 1.0)]:
    mat = material(
        name,
        blend_mode=u.BlendMode.BLEND_TRANSLUCENT,
        shading_model=u.MaterialShadingModel.MSM_UNLIT,
        two_sided=True,
    )
    pins = sh.climate_pins(mat, -1200, 300)
    uv = [sh.node(mat, u.MaterialExpressionTextureCoordinate, -1200, -300 + 80 * i, coordinate_index=i) for i in range(3)]
    wpo = sh.custom(
        mat, FALL.replace("SNOW", "%.1f" % snow),
        {"UV0": uv[0], "UV1": uv[1], "UV2": uv[2], "Air": pins["Air"], "Air2": pins["Air2"], "Wind": pins["Wind"],
         "Time": sh.node(mat, u.MaterialExpressionTime, -1200, -400),
         "Cam": sh.node(mat, u.MaterialExpressionCameraPositionWS, -1200, -480),
         "WP": sh.node(mat, u.MaterialExpressionWorldPosition, -1200, -560)},
        y=-300,
    )
    sh.wire(mat, wpo, P.MP_WORLD_POSITION_OFFSET)
    # Lit by the sky, brighter looking toward the sun so drops catch the light. Flakes are soft discs.
    look = sh.custom(mat, """
float toward = pow(saturate(dot(-V, normalize(Sun.xyz))), 6) * Sun.w * (1 - Air.x * 0.7);
float3 sky = lerp(float3(0.55, 0.6, 0.68), float3(0.85, 0.88, 0.92), SNOW) * lerp(0.25, 1.0, Sun.w);
return sky * (0.6 + toward * 2.5 + Air2.w * 3.0);
""".replace("SNOW", "%.1f" % snow), {"V": sh.node(mat, u.MaterialExpressionCameraVectorWS, -900, 300),
                                     "Sun": pins["Sun"], "Air": pins["Air"], "Air2": pins["Air2"]}, y=200)
    sh.wire(mat, look, P.MP_EMISSIVE_COLOR)
    alpha = sh.custom(mat, """
float2 d = float2(UV0.x, UV0.y * 2 - 1);
float disc = saturate(1.6 - length(d) * 1.6);
float streak = saturate(1 - abs(UV0.x)) * saturate(UV0.y * 3) * saturate((1 - UV0.y) * 1.5);
return SNOW > 0.5 ? disc * 0.9 : streak * (0.16 + 0.12 * Air2.y);
""".replace("SNOW", "%.1f" % snow), {"UV0": uv[0], "Air2": pins["Air2"]}, u.CustomMaterialOutputType.CMOT_FLOAT1, y=450)
    sh.wire(mat, alpha, P.MP_OPACITY)
    save(mat)

# Hoofprints: a dark, damp cup inside a lighter rim of turned earth, packed snow or dust. Per-instance
# custom data: 0 birth time, 1 surface (0 dust, 1 mud, 2 snow), 2 life in seconds. Each print fades
# by itself through a dither, so the pool never needs per-frame updates.
mark = material("HoofMark", used_with_instanced_static_meshes=True, blend_mode=u.BlendMode.BLEND_MASKED)
color = sh.node(mark, u.MaterialExpressionVertexColor, -900, 0)
data = [sh.node(mark, u.MaterialExpressionPerInstanceCustomData, -900, 150 + 80 * i, data_index=i) for i in range(3)]
pins = sh.climate_pins(mark, -900, 500)
clock = sh.node(mark, u.MaterialExpressionTime, -900, 420)
look = sh.custom(mark, """
float rim = A;
float3 dust = float3(0.36, 0.25, 0.14), mud = float3(0.085, 0.05, 0.028), snow = float3(0.55, 0.62, 0.74);
float3 c = Surface < 0.5 ? dust : Surface < 1.5 ? mud : snow;
float3 lip = Surface < 0.5 ? float3(0.66, 0.5, 0.3) : Surface < 1.5 ? float3(0.2, 0.13, 0.07) : float3(0.9, 0.93, 0.98);
c = lerp(c, lip, rim);
Rough = Surface > 0.5 && Surface < 1.5 ? lerp(0.25, 0.55, rim) : 0.9;
return c;
""", {"A": (color, "A"), "Surface": data[1]}, extra=[("Rough", u.CustomMaterialOutputType.CMOT_FLOAT1)])
sh.wire(mark, look, P.MP_BASE_COLOR)
sh.wire(mark, look, P.MP_ROUGHNESS, "Rough")
sh.wire(mark, sh.custom(mark, """
float3 sky = lerp(float3(.030, .046, .085), float3(.07, .076, .085), Air.x * 0.8);
return B * sky;""", {"B": look, "Air": pins["Air"]}), P.MP_EMISSIVE_COLOR)
sh.wire(mark, sh.const(mark, 0.15, -300, 300), P.MP_SPECULAR)
fade = sh.custom(mark, """
float age = saturate((T - Birth) / max(Life, 1.0));
float keep = 1 - age * age;
// Snow refills a print from its rim inward; mud and dust fade as a whole.
keep = Surface > 1.5 ? keep - (1 - R) * age : keep;
// Interleaved gradient noise dissolves the print without sorting or translucency.
float ign = frac(52.9829189 * frac(dot(Pix.xy, float2(0.06711056, 0.00583715))));
return keep - ign + 0.5;
""", {"T": clock, "Birth": data[0], "Life": data[2], "Surface": data[1], "R": (color, "R"),
      "Pix": (sh.node(mark, u.MaterialExpressionScreenPosition, -900, 700), "PixelPosition")},
    u.CustomMaterialOutputType.CMOT_FLOAT1, y=600)
sh.wire(mark, fade, P.MP_OPACITY_MASK)
save(mark)

# The overcast sky: soft grey billows projected onto a cloud layer, drifting with the wind. Fades in
# as cover thickens so the bright atmosphere never shows through a storm.
dome = material("OvercastSky", blend_mode=u.BlendMode.BLEND_TRANSLUCENT,
                shading_model=u.MaterialShadingModel.MSM_UNLIT, two_sided=True)
pins = sh.climate_pins(dome, -1000, 300)
dpins = {"WP": sh.node(dome, u.MaterialExpressionWorldPosition, -1000, -200),
         "Cam": sh.node(dome, u.MaterialExpressionCameraPositionWS, -1000, -100),
         "Air": pins["Air"], "Air2": pins["Air2"], "Wind": pins["Wind"], "Sun": pins["Sun"]}
SKY = sh.LIB + """
float3 dir = normalize(WP - Cam);
float h = saturate(dir.z);
float2 q = dir.xy / max(dir.z + 0.06, 0.06) * 0.55 + Wind.xy * Wind.w * 0.006;
float n = L.F(q * 1.4) * 0.65 + L.N(q * 4.3 + 2.0) * 0.35;
float cover = smoothstep(0.38, 0.92, Air.x);
"""
look = sh.custom(dome, SKY + """
float3 c = lerp(float3(0.66, 0.69, 0.74), float3(0.47, 0.51, 0.58), pow(h, 0.6));
c *= 0.82 + n * 0.36;
// Sun glow through thinner patches, never a disc.
float toSun = pow(saturate(dot(dir, normalize(Sun.xyz))), 8) * (1 - Air2.y);
c += float3(0.35, 0.3, 0.22) * toSun * (1 - cover * 0.6) * Sun.w;
c *= lerp(1.0, 0.5, Air2.y);
c *= lerp(0.04, 1.0, Sun.w);
return c * 1.9 * (1 + Air2.w * 5.0);
""", dpins)
sh.wire(dome, look, P.MP_EMISSIVE_COLOR)
sh.wire(dome, sh.custom(dome, SKY + "return saturate(cover * (0.82 + 0.3 * n));", dpins,
                        u.CustomMaterialOutputType.CMOT_FLOAT1, y=200), P.MP_OPACITY)
save(dome)

for name in ["Precipitation", "Hoofprint", "Overcast"]:
    # Re-importing over an existing mesh opens editor notifications a commandlet cannot show.
    if assets.does_asset_exist(ROOT + "/" + name):
        assets.delete_asset(ROOT + "/" + name)
    task = u.AssetImportTask()
    task.filename = str(project / "build" / "Weather" / (name + ".fbx"))
    task.destination_path = ROOT
    task.automated = True
    task.replace_existing = True
    ui = u.FbxImportUI()
    ui.import_materials = False
    ui.import_textures = False
    d = ui.static_mesh_import_data
    d.set_editor_property("combine_meshes", True)
    d.set_editor_property("auto_generate_collision", False)
    d.set_editor_property("generate_lightmap_u_vs", False)
    d.set_editor_property("remove_degenerates", False)
    d.set_editor_property("vertex_color_import_option", u.VertexColorImportOption.REPLACE)
    d.normal_import_method = u.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS
    task.options = ui
    tools.import_asset_tasks([task])
    mesh = task.get_objects()[0]
    mesh.set_material(0, assets.load_asset(ROOT + {"Precipitation": "/RainFall", "Hoofprint": "/HoofMark", "Overcast": "/OvercastSky"}[name]))
    if name == "Precipitation":
        # Pivots live in the UVs; keep them exact and keep every streak.
        meshes = u.get_editor_subsystem(u.StaticMeshEditorSubsystem) or u.EditorStaticMeshLibrary
        build = meshes.get_lod_build_settings(mesh, 0)
        build.set_editor_property("use_full_precision_u_vs", True)
        build.set_editor_property("remove_degenerates", False)
        meshes.set_lod_build_settings(mesh, 0, build)
    save(mesh)
# Synthesized sounds (Tools/Weather/sounds.py). Beds loop.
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
    if wav.stem in ("Wind", "Rain", "Creek"):
        wave.set_editor_property("looping", True)
    save(wave)
u.log("WEATHER ASSETS BUILT")
