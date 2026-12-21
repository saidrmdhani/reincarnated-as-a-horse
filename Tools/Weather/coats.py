"""Give Naqeeb's coat and every wardrobe piece a weather-aware finish, in place.

Rebuilds /Game/Features/RideNaqeeb/BayPigment and /Game/Features/HorseStyles/Coat with the same
parameters the Rebirth Office drives (CoatColor, MuzzleColor, UseCoat; Color), adding:
  - a broad soft sheen on the coat and a velvet muzzle
  - wet, mud, dust and snow masks anchored to the body through pre-skinned position, driven by the
    custom primitive data UHorseWeathering writes: 0 legs wet, 1 body wet, 2 mud, 3 dust, 4 snow
Run from Tools/Weather/rebuild-valley.sh or on its own with UnrealEditor-Cmd -run=pythonscript.
"""

import sys
from pathlib import Path

import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
import shading as sh  # noqa: E402

edit = u.MaterialEditingLibrary
P = sh.P

body = u.load_asset("/Game/Features/RideNaqeeb/NaqeebBay")
bounds = body.get_bounds()
low = bounds.origin.z - bounds.box_extent.z
high = bounds.origin.z + bounds.box_extent.z
u.log("COAT bounds z %.1f .. %.1f" % (low, high))

WEAR = sh.LIB + """
float h = saturate((Pre.z - LOW) / (HIGH - LOW));
float n = L.F(Pre.xy * 0.09 + Pre.z * 0.05);
float fine = L.N(Pre.xy * 0.45 + Pre.z * 0.3);
float3 c = Col;
float up = N.z;
// Water climbs from the hooves; rain darkens the back, croup and neck first.
float leg = 1 - smoothstep(0.24, 0.34, h + (n - 0.5) * 0.08);
float legWet = D0 * leg * saturate(1.2 - h * 2.5 + D0);
float bodyWet = D1 * saturate(up * 0.9 + 0.45 + (n - 0.5) * 0.4);
float wet = saturate(max(legWet, bodyWet));
// Mud splashes up from the hoof in a ragged line and speckles the belly.
float mudLine = 0.05 + D2 * 0.24 + (n - 0.5) * 0.08;
float mud = (1 - smoothstep(mudLine - 0.025, mudLine + 0.01, h)) * step(0.02, D2);
mud = max(mud, step(0.82, fine) * saturate(-up) * step(h, 0.55) * D2);
// Dust settles pale on the lower legs and belly.
float dust = D3 * (1 - smoothstep(0.12, 0.5, h + (n - 0.5) * 0.1)) * 0.55;
// Snow only rests on the upward planes of the back, neck and croup.
float snow = D4 * smoothstep(0.5, 0.8, up + (n - 0.5) * 0.35) * step(0.45, h);
float3 wetCol = c * 0.55;
wetCol = lerp(dot(wetCol, float3(0.3, 0.59, 0.11)).xxx, wetCol, 1.18);
c = lerp(c, wetCol, wet * 0.9);
c = lerp(c, lerp(float3(0.2, 0.13, 0.07), float3(0.09, 0.055, 0.03), wet), mud * 0.92);
c = lerp(c, float3(0.5, 0.41, 0.29), dust);
c = lerp(c, float3(0.86, 0.89, 0.95), snow);
Rough = lerp(lerp(DRYROUGH, 0.3, wet), 0.5, mud * 0.6);
Rough = lerp(Rough, 0.85, max(dust, snow));
Spec = lerp(DRYSPEC, 0.5, wet);
return c;
"""


def rebuild(path, dry_rough, dry_spec):
    """Insert the wear node between the material's own colour and its outputs. The original graph
    (and every parameter the Rebirth Office drives) stays untouched, so re-running is safe."""
    mat = u.load_asset(path)
    color = edit.get_material_property_input_node(mat, P.MP_BASE_COLOR)
    if isinstance(color, u.MaterialExpressionCustom) and color.get_editor_property("desc") == "Weather wear":
        color = edit.get_inputs_for_material_expression(mat, color)[0]
    data = [sh.node(mat, u.MaterialExpressionScalarParameter, -1100, 300 + 70 * i,
                    parameter_name="Wear%d" % i, use_custom_primitive_data=True, primitive_data_index=i) for i in range(5)]
    # Pre-skinned position exists only per vertex; carry it to the pixel through an interpolator.
    pre = sh.node(mat, u.MaterialExpressionPreSkinnedPosition, -1400, 700)
    carry = sh.node(mat, u.MaterialExpressionVertexInterpolator, -1100, 700)
    assert edit.connect_material_expressions(pre, "", carry, "")
    pins = {"Col": color,
            "Pre": carry,
            "N": sh.node(mat, u.MaterialExpressionVertexNormalWS, -1100, 800)}
    pins.update({"D%d" % i: d for i, d in enumerate(data)})
    code = (WEAR.replace("LOW", "%.2f" % low).replace("HIGH", "%.2f" % high)
            .replace("DRYROUGH", "%.2f" % dry_rough).replace("DRYSPEC", "%.2f" % dry_spec))
    wear = sh.custom(mat, code, pins, x=-500, y=0,
                     extra=[("Rough", u.CustomMaterialOutputType.CMOT_FLOAT1),
                            ("Spec", u.CustomMaterialOutputType.CMOT_FLOAT1)])
    wear.set_editor_property("desc", "Weather wear")
    sh.wire(mat, wear, P.MP_BASE_COLOR)
    sh.wire(mat, wear, P.MP_ROUGHNESS, "Rough")
    sh.wire(mat, wear, P.MP_SPECULAR, "Spec")
    if edit.get_material_property_input_node(mat, P.MP_EMISSIVE_COLOR) is not None:
        # Keep the copper in shadow beneath the pines, now from the weathered colour.
        # Fades with daylight so a coat never glows in the dark.
        fill = sh.custom(mat, "return C * 0.18 * lerp(0.12, 1.0, Sun.w);",
                         {"C": wear, "Sun": sh.collection(mat, "Sun", -700, 400)}, x=-200, y=200)
        sh.wire(mat, fill, P.MP_EMISSIVE_COLOR)
    mat.set_editor_property("used_with_skeletal_mesh", True)
    try:
        edit.recompile_material(mat)
    except RuntimeError:
        pass  # Headless: shaders compile when the game loads the material.
    assert u.EditorAssetLibrary.save_loaded_asset(mat, False)
    u.log("COAT rebuilt " + path)


# A broad, soft sheen across shoulder and haunch on the coat; wardrobe keeps its own finish.
rebuild("/Game/Features/RideNaqeeb/BayPigment", 0.6, 0.34)
rebuild("/Game/Features/HorseStyles/Coat", 0.8, 0.45)
