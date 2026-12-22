"""Environmental motion materials shared by every map: Breeze (foliage) and CloudShade (sun).

Breeze bends grass, flowers and tree crowns with the Climate wind and parts low grass around up to
four horses and the path each has just taken (Pine Valley's Weather collection: Hoof0-3 at the feet,
Trail0-3 where they were a second ago, and how far the path curved in Trail.w). Height above the instance pivot decides grass from
crown, so the meadow behaves the same on a hill as on the valley floor.

CloudShade drifts broad cloud shadows across the ground from the Climate wind clock. Debug.y adds
fair-weather shade for levels that want passing shadows under a clear sky (see ClimateDirector).

import_scene.py and build_assets.py call the builders below. Run this file directly to rebuild both
graphs in place (meshes keep their references), editor closed:
  Tools/Weather/rebuild-motion.sh
"""

import re
import sys
from pathlib import Path

import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
import shading as sh  # noqa: E402

P = u.MaterialProperty
edit = u.MaterialEditingLibrary
assets = u.EditorAssetLibrary

# Pine Valley's live parameters: wind for everything that sways, four horses' feet and their wakes.
WEATHER_PARAMS = [("Wind", (0.3, 0.95, 1, 0))] + [("Hoof%d" % i, (0, 0, -100000, 0)) for i in range(4)] + [
    ("Trail%d" % i, (0, 0, -100000, 0)) for i in range(4)
]


def weather_params(mpc):
    """Give the Weather collection every parameter Breeze reads, keeping existing ones (and their ids)."""
    vectors = list(mpc.get_editor_property("vector_parameters"))
    have = {str(v.get_editor_property("parameter_name")) for v in vectors}
    added = False
    for key, value in WEATHER_PARAMS:
        if key in have:
            continue
        param = u.CollectionVectorParameter()
        param.set_editor_property("parameter_name", key)
        param.set_editor_property("default_value", u.LinearColor(*value))
        vectors.append(param)
        added = True
    if added:
        mpc.set_editor_property("vector_parameters", vectors)
    return added


GUST = sh.LIB + """
float2 dir = normalize(Wind.xy + 1e-4);
float strength = Wind.z;
float along = dot(P.xy, dir);
// Fronts about 25 m apart travel downwind; a slow meander keeps them from reading as stripes.
float front = sin(along * 0.0025 - Wind.w * 2.4 + L.N(P.xy * 0.0009) * 3.0);
float gust = pow(saturate(front * 0.5 + 0.5), 3);
"""

BEND = GUST + """
// Height above the instance pivot (the ground under a clump or tree), so hills bend like flats.
float height = max(LP.z, 0.0);
bool low = height < 90;
float wood = smoothstep(75, 150, height);
float phase = along * 0.0025 - Wind.w * 2.4 + L.N(P.xy * 0.0009) * 3.0;

// Blades weigh nothing: they lie over with the front and quiver as it lets them go.
float freed = pow(saturate(sin(phase + 1.1) * 0.5 + 0.5), 2);
float flick = sin(Seconds * 5.3 + dot(P.xy, float2(.031, .027)));
float stem = saturate(height / 30.0);
float blade = (strength * (0.3 + 1.4 * gust) * 8.0 + flick * strength * (1.4 + 2.6 * freed)) * stem;
float3 grass = float3(dir * blade + float2(-dir.y, dir.x) * flick * strength * (0.8 + 1.6 * freed) * stem, -abs(blade) * .1);

// A crown has mass. It leans late, the higher the later, then rocks back and forth on its trunk
// once the front has gone, while the boughs quiver on their own. The phase drifts slowly across the
// map, so a tree rocks as one body and its neighbour does not rock with it.
float tall = saturate(height / 1100.0);
float lever = pow(tall, 1.6);
float late = 0.45 + 0.7 * tall;
float lean = pow(saturate(sin(phase + late) * 0.5 + 0.5), 3);
float loose = pow(saturate(sin(phase + late + 1.3) * 0.5 + 0.5), 2);
float own = dot(P.xy, float2(.0021, -.0027));
float rock = sin(Seconds * 1.7 + own) * (0.3 + 0.7 * loose);
float across = sin(Seconds * 1.3 + own * 1.6 + 2.0) * 0.4;
float bough = sin(Seconds * 3.9 + dot(P.xy, float2(.013, .011)) + height * .006);
// Wood stiffens as it bends, so a storm does not tear the crown from its trunk.
float give = 1.3 * strength / (1 + 0.5 * strength);
float limb = give * bough * (0.35 + 0.65 * lean) * saturate((height - 60) / 400.0);
float sway = give * ((0.3 + 0.9 * lean) * 37.0 + rock * 18.0) * lever + limb * 3.5;
float3 crown = float3(dir * sway + float2(-dir.y, dir.x) * give * across * 18.0 * lever, -abs(sway) * .08 + limb * 2.5);

float3 o = lerp(grass, crown, wood);
// A horse parts grass, shrubs and the lowest boughs.
float bendable = saturate(height / 40.0) * saturate((240 - height) / 80.0);
float reach = 200 + 120 * saturate(height / 150.0);
// Snow buries the meadow: tufts and flowers sink beneath the cover as it deepens.
o.z -= low ? height * saturate(Gr.z * 1.25 - 0.25) * 0.85 : 0;
// Each horse lays the grass along the path of its last second (HoofWake.h): H is where its feet are, T where
// they were, and T.w how far the path between them swings to the left. Blades are dragged the way the
// horse went, spring up past upright behind it and are standing again where the wake ends.
float4 H[4] = {H0, H1, H2, H3};
float4 T[4] = {T0, T1, T2, T3};
for (int i = 0; i < 4; i++)
{
    float3 seg = T[i].xyz - H[i].xyz;
    float len2 = dot(seg.xy, seg.xy);
    float k = len2 > 1 ? saturate(dot(P.xy - H[i].xy, seg.xy) / len2) : 0;
    float2 went = len2 > 1 ? -seg.xy / sqrt(len2) : 0;
    float3 c = H[i].xyz + seg * k;
    c.xy += float2(went.y, -went.x) * T[i].w * 4.0 * k * (1 - k);
    float2 d = P.xy - c.xy;
    float dist = length(d);
    float push = H[i].w * saturate(1 - dist / lerp(120.0, 85.0, k)) * saturate(1 - abs(P.z - c.z) / reach);
    push = push * push * (3 - 2 * push) * bendable;
    float down = 1 - smoothstep(0.15, 0.6, k);
    float laid = push * (down - 0.32 * smoothstep(0.45, 0.68, k) * (1 - smoothstep(0.68, 1.0, k)));
    o.xy += d / (dist + PART_OVER) * laid * PART + went * laid * 32.0 * saturate(sqrt(len2) / 250.0);
    o.z -= push * down * height * 0.55 * (1 - wood);
}
return o;
"""
# How far a horse parts the grass is a rule with a test, so its numbers live with the rule.
WAKE = (Path(__file__).resolve().parents[2] / "Source/HorseGame/Features/MeadowCover/HoofWake.h").read_text()
for word, constant in (("PART_OVER", "kPartOver"), ("PART", "kPart")):
    BEND = BEND.replace(word, "%.1f" % float(re.search(r"%s = ([\d.]+);" % constant, WAKE).group(1)))

NORMAL = """
float low = LP.z < 90 ? 0.88 : 0;
return normalize(lerp(N, float3(0, 0, 1), low));
"""

GLOW = GUST + """
float height = max(LP.z, 0.0);
float3 fill = F;
fill += height < 90 ? C * 0.22 * lerp(0.3, 1.0, Sun.w) * (1 - Air.x * 0.65) : 0;
float tip = height < 90 ? saturate(height / 35.0) : 0.4 * saturate((height - 200) / 700.0);
float back = saturate(dot(-V, Ld)) * (1 - Air.x * 0.85);
float glow = pow(back, 6) * 2.4 + pow(back, 2) * 0.25;
// A passing gust turns the paler side of the blades toward the eye.
float sheen = height < 90 ? gust * strength * 0.12 : 0;
return fill + C * float3(1.25, 1.2, 0.45) * glow * tip * Sun.w + C * sheen;
"""


def breeze(wind, weather):
    """Foliage pays for vertex motion. Gust fronts sweep downwind: grass lies over first, crowns lean
    late and rock on their trunks after it, and hooves lay the low grass and let it spring back."""
    s = sh.surface(wind, normal_override=True)
    position, clock = s["position"], s["clock"]
    local = sh.node(wind, u.MaterialExpressionLocalPosition, -1800, 1500,
                    included_offsets=u.PositionIncludedOffsets.EXCLUDE_OFFSETS,
                    local_origin=u.LocalPositionOrigin.INSTANCE)
    view = sh.node(wind, u.MaterialExpressionCameraVectorWS, -1800, 1000)
    sun = sh.node(wind, u.MaterialExpressionSkyAtmosphereLightDirection, -1800, 1100)

    def param(key, y):
        return sh.node(wind, u.MaterialExpressionCollectionParameter, -1800, y, collection=weather, parameter_name=key)

    pins = {"P": position, "LP": local, "Seconds": clock, "Wind": s["pins"]["Wind"], "Gr": s["pins"]["Ground"]}
    pins.update({"H%d" % i: param("Hoof%d" % i, 1200 + 60 * i) for i in range(4)})
    pins.update({"T%d" % i: param("Trail%d" % i, 1700 + 60 * i) for i in range(4)})
    sh.wire(wind, sh.custom(wind, BEND, pins, y=-600), P.MP_WORLD_POSITION_OFFSET)
    sh.wire(wind, sh.custom(wind, NORMAL, {"N": (s["shade"], "Nrm"), "LP": local}, y=150), P.MP_NORMAL)
    sh.wire(wind, sh.custom(wind, GLOW, {"F": s["fill"], "C": s["shade"], "P": position, "LP": local, "V": view,
                                         "Ld": sun, "Wind": s["pins"]["Wind"], "Air": s["pins"]["Air"],
                                         "Sun": s["pins"]["Sun"]}, y=350), P.MP_EMISSIVE_COLOR)


SHADE = sh.LIB + """
float2 dir = Wind.xy;
float3 toSun = normalize(Sun.xyz + float3(0, 0, 1e-3));
float2 onLayer = P.xy + toSun.xy / max(toSun.z, 0.2) * max(6000 - P.z, 0);
// A level may ask for fair-weather shade (Debug.y): smaller fair-weather clouds, so their edges
// keep crossing a small field instead of one patch covering it for minutes.
float fair = saturate(Dbg.y);
float scale = 1 + 1.2 * saturate(fair * 2.5);
float2 q = (onLayer * 0.00011 - dir * Wind.w * 0.045) * scale;
float n = L.F(q) * 0.8 + L.N(q * 3.1 + 9.0) * 0.2;
float cover = Air.x + fair;
// Clear skies keep a few rare drifting patches; broken cloud shades about half the valley.
float threshold = lerp(0.86, 0.3, saturate(cover * 1.15));
float inside = smoothstep(threshold - 0.08, threshold + 0.1, n);
// Fair-weather shade is lighter so riders and the route stay readable inside it.
return lerp(1.0, lerp(0.3, 0.5, saturate(fair * 3) * saturate(1 - Air.x * 2)), inside).xxx;
"""


def cloud_shade(shade):
    """Broad cloud shade on the sun. Patches drift with the wind and sit on a layer 60 m up, so they
    slide across slopes the way real cloud shadows do. Coverage follows the Climate cloud channel."""
    pins = sh.climate_pins(shade, -900, 0)
    position = sh.node(shade, u.MaterialExpressionWorldPosition, -900, -200)
    sh.wire(shade, sh.custom(shade, SHADE, {"P": position, "Wind": pins["Wind"], "Sun": pins["Sun"], "Air": pins["Air"],
                                            "Dbg": pins["Debug"]}), P.MP_EMISSIVE_COLOR)


def rebuild(path, build, *args, **props):
    # Assets loaded at start-up cannot have their expressions deleted, so rebuild-motion.sh moves the
    # old asset aside and this creates it afresh at the same path. Meshes reference it by path.
    assert not assets.does_asset_exist(path), path + " still exists; run Tools/Weather/rebuild-motion.sh"
    folder, name = path.rsplit("/", 1)
    mat = u.AssetToolsHelpers.get_asset_tools().create_asset(name, folder, u.Material, u.MaterialFactoryNew())
    for key, value in props.items():
        mat.set_editor_property(key, value)
    build(mat, *args)
    assert assets.save_loaded_asset(mat, False), path
    u.log("rebuilt " + path)


def patch():
    weather = assets.load_asset("/Game/Features/PineValley/Weather")
    assert weather, "Pine Valley's Weather collection is missing; run Tools/Weather/rebuild-valley.sh"
    if weather_params(weather):
        assert assets.save_loaded_asset(weather, False)
        u.log("added Trail0-3 to /Game/Features/PineValley/Weather")
    rebuild("/Game/Features/PineValley/Breeze", breeze, weather, tangent_space_normal=False,
            used_with_instanced_static_meshes=True)
    rebuild(sh.ROOT + "/CloudShade", cloud_shade, material_domain=u.MaterialDomain.MD_LIGHT_FUNCTION)


if __name__ == "__main__":
    patch()
