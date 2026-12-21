import sys
from pathlib import Path
import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Weather"))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "StreamFord"))
import shading as sh  # noqa: E402
from apply_flow import apply_stream_flow  # noqa: E402

root = "/Game/Features/PineValley"
tools = u.AssetToolsHelpers.get_asset_tools()
assets = u.EditorAssetLibrary
level = u.get_editor_subsystem(u.LevelEditorSubsystem)
actors = u.get_editor_subsystem(u.EditorActorSubsystem)
edit = u.MaterialEditingLibrary
P = u.MaterialProperty


def spawn(cls, pos=(0, 0, 0), rot=(0, 0, 0)):
    return actors.spawn_actor_from_class(cls, u.Vector(*pos), u.Rotator(*rot))


def node(mat, cls, x=-600, y=0, **props):
    expr = edit.create_material_expression(mat, cls, x, y)
    for key, value in props.items():
        expr.set_editor_property(key, value)
    return expr


def const(mat, value, x=-300, y=0):
    return node(mat, u.MaterialExpressionConstant, x, y, r=value)


def custom(mat, code, pins, out=u.CustomMaterialOutputType.CMOT_FLOAT3, x=-350, y=0):
    """HLSL with named inputs. Each pin is an expression or (expression, output name)."""
    expr = node(mat, u.MaterialExpressionCustom, x, y, output_type=out, code=code)
    inputs = []
    for key in pins:
        pin = u.CustomInput()
        pin.set_editor_property("input_name", key)
        inputs.append(pin)
    expr.set_editor_property("inputs", inputs)
    for key, src in pins.items():
        src, output = src if isinstance(src, tuple) else (src, "")
        assert edit.connect_material_expressions(src, output, expr, key), key
    return expr


def wire(mat, expr, prop, output=""):
    assert edit.connect_material_property(expr, output, prop), str(prop)


def material(name, **props):
    mat = tools.create_asset(name, root, u.Material, u.MaterialFactoryNew())
    for key, value in props.items():
        mat.set_editor_property(key, value)
    return mat


# Shared live parameters: wind for everything that sways and up to four nearby hooves.
def create_weather_collection():
    collection_asset = tools.create_asset(
        "Weather", root, u.MaterialParameterCollection, u.MaterialParameterCollectionFactoryNew()
    )
    vectors = []
    for key, value in [("Wind", (0.3, 0.95, 1, 0))] + [
        ("Hoof%d" % i, (0, 0, -100000, 0)) for i in range(4)
    ]:
        param = u.CollectionVectorParameter()
        param.set_editor_property("parameter_name", key)
        param.set_editor_property("default_value", u.LinearColor(*value))
        vectors.append(param)
    collection_asset.set_editor_property("vector_parameters", vectors)
    assets.save_loaded_asset(collection_asset, False)
    return collection_asset


def collection(mat, key, x=-900, y=0):
    return node(
        mat, u.MaterialExpressionCollectionParameter, x, y, collection=mpc, parameter_name=key
    )


# Matte painted surfaces. The faint cool fill keeps shade blue and lets the warm sun read.
FILL = """
float3 shade = lerp(float3(.030, .046, .085), float3(.055, .060, .070), saturate(N.z * .5 + .5));
return C * shade + C * A * 5.0;
"""


def paint(mat):
    color = node(mat, u.MaterialExpressionVertexColor, -900, 0)
    normal = node(mat, u.MaterialExpressionVertexNormalWS, -900, 200)
    wire(mat, color, P.MP_BASE_COLOR)
    wire(mat, const(mat, 0.92, -300, 100), P.MP_ROUGHNESS)
    wire(mat, const(mat, 0.12, -300, 160), P.MP_SPECULAR)
    return color, normal


def import_mesh(name):
    task = u.AssetImportTask()
    task.filename = str(
        Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir()))
        / "build"
        / (name + ".fbx")
    )
    task.destination_path = root
    task.automated = True
    task.replace_existing = True
    task.replace_existing_settings = True
    ui = u.FbxImportUI()
    ui.import_materials = False
    ui.import_textures = False
    data = ui.static_mesh_import_data
    data.set_editor_property("combine_meshes", True)
    data.set_editor_property("auto_generate_collision", False)
    data.set_editor_property("generate_lightmap_u_vs", False)
    data.set_editor_property(
        "vertex_color_import_option", u.VertexColorImportOption.REPLACE
    )
    data.normal_import_method = u.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS
    task.options = ui
    tools.import_asset_tasks([task])
    return task.get_objects()[0]


def update_crossing():
    for name, material_name in [("Valley", "Paint"), ("Grove", "Paint"), ("Foliage", "Breeze")]:
        mesh = import_mesh(name)
        mesh.set_material(0, assets.load_asset(root + "/" + material_name))
        mesh.get_editor_property("body_setup").set_editor_property(
            "collision_trace_flag", u.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE
        )
        assert assets.save_loaded_asset(mesh, False), name
    u.log("Pine Valley crossing meshes saved")


_, switches, _ = u.SystemLibrary.parse_command_line(u.SystemLibrary.get_command_line())
if any(switch.casefold() == "pinecrossingmeshes" for switch in switches):
    update_crossing()
    raise SystemExit(0)

mpc = create_weather_collection()
assert level.new_level(root + "/PineTrail")
MESHES = ["Valley", "Grove", "Foliage", "Sails", "Clouds", "Current", "Water", "Leaves", "Birds", "Tuft", "Droplet", "Puff", "Ring", "Smoke"]
# Import first. Building meshes while new shaders compile needs an editor window.
imported = {name: import_mesh(name) for name in MESHES}
# Painted surfaces share the Weather slice's shading: each family soaks, shines and holds snow in
# its own way, and the stream banks carry a dark wet band just above the waterline.
mat = material("Paint", tangent_space_normal=False)
s = sh.surface(mat, waterline=(-760, -40, -10))
wire(mat, s["fill"], P.MP_EMISSIVE_COLOR)
assets.save_loaded_asset(mat)

# Foliage pays for vertex motion. Gust fronts sweep downwind across the valley: grass flicks first,
# pine crowns lag behind and sway from a rigid base, and hooves part the low grass.
wind = material("Breeze", tangent_space_normal=False, used_with_instanced_static_meshes=True)
s = sh.surface(wind, normal_override=True)
position, clock, normal = s["position"], s["clock"], s["normal"]
view = node(wind, u.MaterialExpressionCameraVectorWS, -1800, 1000)
sun = node(wind, u.MaterialExpressionSkyAtmosphereLightDirection, -1800, 1100)
pins = {"P": position, "Seconds": clock, "Wind": s["pins"]["Wind"], "Gr": s["pins"]["Ground"]}
pins.update({"H%d" % i: collection(wind, "Hoof%d" % i, -1800, 1200 + 60 * i) for i in range(4)})
GUST = sh.LIB + """
float2 dir = normalize(Wind.xy + 1e-4);
float strength = Wind.z;
float along = dot(P.xy, dir);
// Fronts about 25 m apart travel downwind; a slow meander keeps them from reading as stripes.
float front = sin(along * 0.0025 - Wind.w * 2.4 + L.N(P.xy * 0.0009) * 3.0);
float gust = pow(saturate(front * 0.5 + 0.5), 3);
"""
bend = custom(
    wind,
    GUST + """
float height = max(P.z, 0.0);
bool low = height < 90;
float flick = sin(Seconds * 5.3 + dot(P.xy, float2(.031, .027)));
// Crowns answer the same front a moment later and more slowly than the grass beneath them.
float lag = sin(Wind.w * 1.1 - along * 0.0025 + 1.2 + dot(P.xy, float2(.002, -.003)));
float sway = low ? (strength * (0.3 + 1.4 * gust) + flick * strength * 0.35) * 6.5 * saturate(height / 30.0)
                 : (strength * (0.35 + 0.9 * gust) + lag * 0.3 * strength) * 20.0 * pow(saturate(height / 1100.0), 1.6);
float3 o = float3(dir * sway + float2(-dir.y, dir.x) * flick * (low ? 1.2 : 0.0) * strength, -abs(sway) * .08);
float bendable = low ? saturate(height / 40.0) : 0;
// Snow buries the meadow: tufts and flowers sink beneath the cover as it deepens.
o.z -= low ? height * saturate(Gr.z * 1.25 - 0.25) * 0.85 : 0;
float4 H[4] = {H0, H1, H2, H3};
for (int i = 0; i < 4; i++)
{
    float2 d = P.xy - H[i].xy;
    float dist = length(d);
    float push = H[i].w * saturate(1 - dist / 120.0) * saturate(1 - abs(P.z - H[i].z) / 200.0);
    push = push * push * (3 - 2 * push) * bendable;
    o.xy += d / (dist + 1) * push * 40.0;
    o.z -= push * height * 0.5;
}
return o;
""",
    pins,
    y=-600,
)
wire(wind, bend, P.MP_WORLD_POSITION_OFFSET)
wire(
    wind,
    custom(
        wind,
        """
float low = P.z < 90 ? 0.88 : 0;
return normalize(lerp(N, float3(0, 0, 1), low));
""",
        {"N": (s["shade"], "Nrm"), "P": position},
        y=150,
    ),
    P.MP_NORMAL,
)
wire(
    wind,
    custom(
        wind,
        GUST + """
float height = max(P.z, 0.0);
float3 fill = F;
fill += height < 90 ? C * 0.22 * lerp(0.3, 1.0, Sun.w) * (1 - Air.x * 0.65) : 0;
float tip = height < 90 ? saturate(height / 35.0) : 0.4 * saturate((height - 200) / 700.0);
float back = saturate(dot(-V, Ld)) * (1 - Air.x * 0.85);
float glow = pow(back, 6) * 2.4 + pow(back, 2) * 0.25;
// A passing gust turns the paler side of the blades toward the eye.
float sheen = height < 90 ? gust * strength * 0.12 : 0;
return fill + C * float3(1.25, 1.2, 0.45) * glow * tip * Sun.w + C * sheen;
""",
        {"F": s["fill"], "C": s["shade"], "P": position, "V": view, "Ld": sun, "Wind": s["pins"]["Wind"],
         "Air": s["pins"]["Air"], "Sun": s["pins"]["Sun"]},
        y=350,
    ),
    P.MP_EMISSIVE_COLOR,
)
assets.save_loaded_asset(wind, False)

# The stream: a clear current that follows the channel, faster mid-stream than at the banks.
# The pebbled bed shows through the shallows and deeper water absorbs colour. Foam gathers on banks
# and stones, rain stipples the surface and every wading hoof pushes out its own rings.
water = material(
    "Stream",
    blend_mode=u.BlendMode.BLEND_TRANSLUCENT,
    translucency_lighting_mode=u.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING,
    tangent_space_normal=False,
)
depth = node(water, u.MaterialExpressionSubtract, -900, 0)
edit.connect_material_expressions(
    node(water, u.MaterialExpressionSceneDepth, -1200, -60), "", depth, "A"
)
edit.connect_material_expressions(
    node(water, u.MaterialExpressionPixelDepth, -1200, 60), "", depth, "B"
)
position = node(water, u.MaterialExpressionWorldPosition, -1200, 200)
clock = node(water, u.MaterialExpressionTime, -1200, 320)
view = node(water, u.MaterialExpressionCameraVectorWS, -1200, 440)
cp = sh.climate_pins(water, -1200, 560)
FLOW = sh.LIB + """
float d = max(D, 0);
float across = saturate(1 - abs(P.x + 400) / 300.0);
float speed = 70.0 + 170.0 * across;
float2 q = float2(P.x * 0.024, (P.y - T * speed) * 0.016);
// Broad swells from one smooth octave; finer detail is added near the eye only (see the normal).
float n0 = L.N(q);
float e = 0.04;
float2 slope = float2(L.N(q + float2(e, 0)) - n0, L.N(q + float2(0, e)) - n0) / e * float2(0.024, 0.016) * 22.0;
// Gentle, broad swells: a stylized current, not brushed metal at grazing angles.
slope *= (0.5 + 0.5 * across) * 0.38;
float edge = 1 - saturate(d / 22.0);
float streak = L.N(float2(P.x * 0.06, (P.y - T * speed) * 0.006)) * 0.6 + L.N(q * 2.7) * 0.4;
float foam = saturate((edge * 1.2 + streak * 0.6 - 0.86 + Air.y * 0.08) * 9.0);
"""
pins = {"D": depth, "P": position, "T": clock, "V": view, "Air": cp["Air"]}
wire(
    water,
    custom(
        water,
        FLOW
        + """
float3 c = lerp(float3(.36, .86, .78), float3(.03, .48, .56), saturate(d / 28.0));
c = lerp(c, float3(.02, .26, .38), saturate((d - 40) / 150.0));
// Broken caustic light dances on the shallow bed beneath the surface.
float2 cq = float2(P.x * 0.045, (P.y - T * speed * 0.6) * 0.03);
float caustic = pow(1 - abs(L.N(cq) * 2 - 1), 5) * pow(1 - abs(L.N(cq * 1.7 + 4.1) * 2 - 1), 3);
c += caustic * (1 - saturate(d / 45.0)) * float3(0.55, 0.65, 0.5) * (1 - Air.x * 0.8);
float fresnel = pow(1 - saturate(abs(V.z)), 5);
float3 sky = lerp(float3(.55, .74, .95), float3(.42, .46, .52), Air.x);
c = lerp(c, sky, fresnel * 0.7);
// Rain greys and roughens the surface a little.
c = lerp(c, c * 0.8 + 0.05, Air.y * 0.4);
return lerp(c, float3(1, 1, 1), foam);
""",
        pins,
    ),
    P.MP_BASE_COLOR,
)
wire(
    water,
    custom(
        water,
        FLOW + """
// At grazing angles the surface mirrors the sky and hides the bed, as real water does.
float fresnel = pow(1 - saturate(abs(V.z)), 5);
return max(max(lerp(0.32, 0.9, saturate(d / 70.0)), foam), fresnel * 0.95);""",
        pins,
        u.CustomMaterialOutputType.CMOT_FLOAT1,
        y=150,
    ),
    P.MP_OPACITY,
)
npins = dict(pins)
npins.update({"H%d" % i: collection(water, "Hoof%d" % i, -1200, 900 + 60 * i) for i in range(4)})
npins["Cam"] = node(water, u.MaterialExpressionCameraPositionWS, -1200, 1200)
wire(
    water,
    custom(
        water,
        FLOW
        + """
float2 g = slope;
g += L.Rings(P.xy, T, Air.y * 0.9) * Air.y * 1.4;
// Wakes: rings spread from every horse standing in the water and drift downstream.
float4 H[4] = {H0, H1, H2, H3};
for (int i = 0; i < 4; i++)
{
    if (H[i].w <= 0 || H[i].z > -12) continue;
    float2 dd = P.xy - H[i].xy - float2(0, 25.0);
    float r = length(dd) + 1e-3;
    g += dd / r * sin(r * 0.2 - T * 9.0) * exp(-r / 110.0) * 0.45;
}
// Ripple detail near the eye only: far water settles into a calm, alias-free mirror.
float far = saturate(1 - length(P - Cam) / 1800.0);
float2 q2 = q * 3.1 + 7.0;
float m0 = L.N(q2);
g += float2(L.N(q2 + float2(e, 0)) - m0, L.N(q2 + float2(0, e)) - m0) / e * float2(0.024, 0.016) * 3.1 * 4.0 * far * far;
// Flatten the surface at grazing angles so reflections never dip below the horizon into dark streaks.
float graze = saturate(abs(V.z) * 5.0);
return normalize(float3(-g * 0.6 * (0.3 + 0.7 * far) * graze, 1));
""",
        npins,
        y=300,
    ),
    P.MP_NORMAL,
)
wire(water, custom(water, "return 0.05 + Air.y * 0.12 + saturate(length(P - Cam) / 4000.0) * 0.12;",
                   {"Air": cp["Air"], "P": position, "Cam": npins["Cam"]}, u.CustomMaterialOutputType.CMOT_FLOAT1, y=450), P.MP_ROUGHNESS)
wire(water, const(water, 0.9, -300, 510), P.MP_SPECULAR)
wire(water, const(water, 1.03, -300, 570), P.MP_REFRACTION)
apply_stream_flow(water)
assets.save_loaded_asset(water, False)

# Cut-paper clouds: cream where the sun reaches, sky blue underneath. Gathering weather turns them
# slate and lightning lights them from inside.
cloud = material("Cloud", shading_model=u.MaterialShadingModel.MSM_UNLIT)
normal = node(cloud, u.MaterialExpressionVertexNormalWS, -900, 0)
sun = node(cloud, u.MaterialExpressionSkyAtmosphereLightDirection, -900, 150)
cp = sh.climate_pins(cloud, -900, 300)
wire(
    cloud,
    custom(
        cloud,
        """
float up = saturate(N.z * .5 + .55);
float lit = saturate(dot(N, L)) * 0.25;
float3 fair = lerp(float3(.60, .72, .93), float3(1.0, .95, .86), up) * (2.6 + lit * 2.6);
float3 grey = lerp(float3(.42, .45, .52), float3(.78, .8, .84), up) * (1.6 + lit);
float3 c = lerp(fair, grey, saturate(Air.x * 1.2 - 0.25));
c = lerp(c, c * 0.45, Air2.y);
c *= lerp(0.05, 1.0, Sun.w);
return c * (1 + Air2.w * 4.0);
""",
        {"N": normal, "L": sun, "Air": cp["Air"], "Air2": cp["Air2"], "Sun": cp["Sun"]},
    ),
    P.MP_EMISSIVE_COLOR,
)
assets.save_loaded_asset(cloud, False)

# Leaves fall and wrap through nine metres. Alpha holds each leaf's phase.
DRIFT = """
float phase = A;
float fall = frac(T * 0.045 + phase) * 900.0;
float drift = sin(T * 0.9 + phase * 40.0) * 70.0;
return float3(drift, cos(T * 0.7 + phase * 25.0) * 45.0, -fall);
"""
# Birds flap their wings. Alpha marks how far each wing vertex travels.
FLAP = """
float phase = dot(L.xy, float2(0.0011, 0.0017));
return float3(0, 0, A * 38.0 * sin(T * 8.5 + phase * 6.2831));
"""
for name, code in [("Drift", DRIFT), ("Flock", FLAP)]:
    mover = material(name, two_sided=True)
    color, normal = paint(mover)
    wire(mover, custom(mover, FILL, {"C": color, "A": (color, "A"), "N": normal}), P.MP_EMISSIVE_COLOR)
    pins = {"A": (color, "A"), "T": node(mover, u.MaterialExpressionTime, -900, 300)}
    if name == "Flock":
        pins["L"] = node(mover, u.MaterialExpressionLocalPosition, -900, 400)
    wire(mover, custom(mover, code, pins, y=-300), P.MP_WORLD_POSITION_OFFSET)
    assets.save_loaded_asset(mover, False)

# Dust and splashes catch the light from every side.
spray = material("Spray", used_with_instanced_static_meshes=True)
color, normal = paint(spray)
# Per-instance custom data 0 turns a pale dust puff or a clear droplet into a dark fleck of mud.
mud = node(spray, u.MaterialExpressionPerInstanceCustomData, -900, 300, data_index=0)
tint = custom(spray, "return lerp(C, float3(0.07, 0.045, 0.025), saturate(M));", {"C": color, "M": mud}, y=100)
wire(spray, tint, P.MP_BASE_COLOR)
wire(spray, custom(spray, "return lerp(C * 0.4, C * 0.05, saturate(M));", {"C": color, "M": mud}, y=300),
     P.MP_EMISSIVE_COLOR)
wire(spray, custom(spray, "return lerp(0.92, 0.35, saturate(M));", {"M": mud}, u.CustomMaterialOutputType.CMOT_FLOAT1, y=450),
     P.MP_ROUGHNESS)
assets.save_loaded_asset(spray, False)

# Chimney smoke: each puff leaves the chimney mouth, swells, rises and is carried downwind, then
# vanishes and starts again. Rain presses it low; a calm evening lets it climb.
smoke = material("ChimneySmoke")
color, normal = paint(smoke)
cp = sh.climate_pins(smoke, -900, 500)
wire(smoke, custom(smoke, FILL, {"C": color, "A": (color, "A"), "N": normal}), P.MP_EMISSIVE_COLOR)
uv1 = node(smoke, u.MaterialExpressionTextureCoordinate, -900, 300, coordinate_index=1)
uv2 = node(smoke, u.MaterialExpressionTextureCoordinate, -900, 380, coordinate_index=2)
wire(smoke, custom(smoke, """
float age = frac(T * 0.07 + A);
float3 mouth = float3(M1.x * 100, -M1.y * 100, M2.x * 100);
float3 local = WP - mouth - float3(0, 0, -20);
float rise = age * 650 * (1 - Air.y * 0.45);
float2 carry = Wind.xy * Wind.z * age * age * 900 + float2(sin(T * 0.5 + A * 20), cos(T * 0.4 + A * 13)) * age * 60;
float size = (0.4 + 2.6 * age) * saturate(age * 8) * saturate((1 - age) * 3);
return mouth + float3(carry, rise) + local * size - WP;
""", {"T": node(smoke, u.MaterialExpressionTime, -900, 200), "A": (color, "A"), "M1": uv1, "M2": uv2,
      "WP": node(smoke, u.MaterialExpressionWorldPosition, -900, 450), "Wind": cp["Wind"], "Air": cp["Air"]}, y=-300),
     P.MP_WORLD_POSITION_OFFSET)
assets.save_loaded_asset(smoke, False)

meshes = {
    "Valley": mat,
    "Grove": mat,
    "Foliage": wind,
    "Sails": mat,
    "Clouds": cloud,
    "Current": mat,
    "Water": water,
    "Leaves": assets.load_asset(root + "/Drift"),
    "Birds": assets.load_asset(root + "/Flock"),
    "Smoke": smoke,
    # Instanced or pooled at runtime by ValleyMotion and HoofSpray. Not placed in the level.
    "Tuft": wind,
    "Droplet": spray,
    "Puff": spray,
    "Ring": spray,
}
for name, surface in meshes.items():
    mesh = imported[name]
    mesh.set_material(0, surface)
    if name in ("Valley", "Grove", "Foliage"):
        mesh.get_editor_property("body_setup").set_editor_property(
            "collision_trace_flag", u.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE
        )
    assets.save_loaded_asset(mesh, False)
    if name in ["Tuft", "Droplet", "Puff", "Ring"]:
        continue
    actor = spawn(u.StaticMeshActor)
    comp = actor.static_mesh_component
    comp.set_static_mesh(mesh)
    if name != "Valley":
        comp.set_collision_enabled(u.CollisionEnabled.NO_COLLISION)
    if name in ["Sails", "Clouds", "Current", "Birds"]:
        comp.set_mobility(u.ComponentMobility.MOVABLE)
        actor.set_editor_property("tags", ["Valley" + name])
    if name in ["Clouds", "Current", "Water", "Leaves", "Birds", "Smoke"]:
        comp.set_cast_shadow(False)
    if name == "Smoke":
        # The puffs travel metres from where they are modelled.
        comp.set_editor_property("bounds_scale", 40.0)
    if name in ["Foliage", "Leaves"]:
        # Distant sway is invisible at play size. Skip it there.
        comp.set_editor_property("world_position_offset_disable_distance", 6000)
    u.log("EXTENTS " + str(actor.get_actor_bounds(False)))
for y in (-105, 105):
    spawn(u.PlayerStart, (-1800, y, 110))
# A low golden sun ahead of the start shines through gaps in the pines toward the rider.
sun = spawn(u.DirectionalLight, (0, 0, 900), (0, -17, 198))
light = sun.light_component
light.set_mobility(u.ComponentMobility.MOVABLE)
light.set_intensity(10)
light.set_light_color(u.LinearColor(1, 0.76, 0.5, 1))
light.set_editor_property("light_source_angle", 3.0)
light.set_editor_property("atmosphere_sun_light", True)
light.set_editor_property("enable_light_shaft_occlusion", True)
light.set_editor_property("occlusion_mask_darkness", 0.55)
light.set_editor_property("enable_light_shaft_bloom", True)
light.set_editor_property("bloom_scale", 0.12)
light.set_editor_property("bloom_threshold", 0.6)
light.set_editor_property("bloom_tint", u.Color(255, 214, 160, 255))
spawn(u.SkyAtmosphere)
sky = spawn(u.SkyLight, (0, 0, 800))
sky.light_component.set_mobility(u.ComponentMobility.MOVABLE)
sky.light_component.set_editor_property("real_time_capture", True)
sky.light_component.set_light_color(u.LinearColor(0.82, 0.9, 1.15, 1))
# Reflections that dip below the horizon see meadow and soil, not black.
sky.light_component.set_editor_property("lower_hemisphere_is_black", False)
sky.light_component.set_editor_property("lower_hemisphere_color", u.LinearColor(0.09, 0.11, 0.06, 1))
fog = spawn(u.ExponentialHeightFog, (0, 0, 150)).component
fog.set_fog_density(0.03)
fog.set_start_distance(1800)
fog.set_fog_height_falloff(0.12)
fog.set_fog_inscattering_color(u.LinearColor(0.36, 0.5, 0.78, 1))
# Grade for a vivid diorama: saturated greens and water, warm highlights and blue shade.
post = spawn(u.PostProcessVolume)
post.set_editor_property("unbound", True)
s = post.settings
for key, value in [
    ("bloom_intensity", 0.55),
    ("bloom_threshold", 1.2),
    ("auto_exposure_bias", 0.15),
    ("color_saturation", u.Vector4(1.12, 1.12, 1.12, 1.12)),
    ("color_contrast", u.Vector4(1.06, 1.06, 1.06, 1.0)),
    ("color_gain_shadows", u.Vector4(0.9, 0.96, 1.12, 1.0)),
    ("color_gain_highlights", u.Vector4(1.05, 1.0, 0.93, 1.0)),
    ("white_temp", 6100.0),
    ("vignette_intensity", 0.35),
    ("film_toe", 0.5),
    ("film_slope", 0.82),
    ("motion_blur_amount", 0.0),
]:
    s.set_editor_property("override_" + key, True)
    s.set_editor_property(key, value)
post.set_editor_property("settings", s)
assert level.save_current_level()
