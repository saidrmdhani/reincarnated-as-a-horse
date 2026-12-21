"""Shared surface shading for weather-aware Unreal materials, built from Python.

Import this from an Unreal Python script (Tools/PineValley/import_scene.py does) and call
surface(mat, ...) to wire a lit, vertex-painted diorama surface that responds to the Climate
collection: wetness, puddles in hollows, snow on exposed planes, rain ripples, cloud and night fill.

Meshes describe themselves through three UV channels written by the Blender generators:
  UV0  metres across the face, U along its longest edge (wood grain runs along U)
  UV1  x = family / 16 (see FAMILY), y = shelter 0 open .. 1 covered by a roof, deck or canopy
  UV2  x = drainage 0 hollow .. 0.5 level .. 1 raised crown, y = baked contact darkness 0..1

Every family has a physical response in the FAMILY table: how much water it soaks up, how rough it
is dry and wet, how readily snow sticks, and how much hillside-scale colour variation it carries.
"""

import unreal as u

FAMILY = {
    "painted": 0, "grass": 1, "soil": 2, "wood": 3, "stone": 4, "roof": 5, "plaster": 6, "snowcap": 7,
    "foliage": 8, "bark": 9, "metal": 10, "glass": 11, "bed": 12, "mountain": 13, "cloth": 14, "deco": 15,
}

edit = u.MaterialEditingLibrary
P = u.MaterialProperty
ROOT = "/Game/Features/Weather"


def node(mat, cls, x=-600, y=0, **props):
    expr = edit.create_material_expression(mat, cls, x, y)
    for key, value in props.items():
        expr.set_editor_property(key, value)
    return expr


def const(mat, value, x=-300, y=0):
    return node(mat, u.MaterialExpressionConstant, x, y, r=value)


def custom(mat, code, pins, out=u.CustomMaterialOutputType.CMOT_FLOAT3, x=-350, y=0, extra=()):
    """HLSL with named inputs. Each pin is an expression or (expression, output name).
    extra lists (name, CustomMaterialOutputType) additional outputs the code assigns to."""
    expr = node(mat, u.MaterialExpressionCustom, x, y, output_type=out, code=code)
    inputs = []
    for key in pins:
        pin = u.CustomInput()
        pin.set_editor_property("input_name", key)
        inputs.append(pin)
    expr.set_editor_property("inputs", inputs)
    outputs = []
    for name, kind in extra:
        o = u.CustomOutput()
        o.set_editor_property("output_name", name)
        o.set_editor_property("output_type", kind)
        outputs.append(o)
    if outputs:
        expr.set_editor_property("additional_outputs", outputs)
    for key, src in pins.items():
        src, output = src if isinstance(src, tuple) else (src, "")
        assert edit.connect_material_expressions(src, output, expr, key), key
    return expr


def wire(mat, expr, prop, output=""):
    assert edit.connect_material_property(expr, output, prop), str(prop)


_climate = None


def climate(fresh=False):
    """The shared Climate parameter collection, created on first use (or rebuilt when fresh)."""
    global _climate
    if _climate:
        return _climate
    path = ROOT + "/Climate"
    if fresh and u.EditorAssetLibrary.does_asset_exist(path):
        u.EditorAssetLibrary.delete_asset(path)
    if u.EditorAssetLibrary.does_asset_exist(path):
        _climate = u.load_asset(path)
        return _climate
    tools = u.AssetToolsHelpers.get_asset_tools()
    mpc = tools.create_asset("Climate", ROOT, u.MaterialParameterCollection, u.MaterialParameterCollectionFactoryNew())
    vectors = []
    for key, value in [
        ("Air", (0.1, 0, 0, 0)),      # cloud, rain, snow, fog
        ("Air2", (0, 0, 0, 0)),       # mist, storm, cold, lightning flash
        ("Ground", (0, 0, 0, 0)),     # wet, puddle, snow cover, drip
        ("Wind", (0.3, 0.95, 0.6, 0)),  # direction xy, strength, wind clock (s)
        ("Sun", (0.3, 0.1, 0.3, 1)),  # direction toward the sun, daylight 0..1
        ("Debug", (0, 0, 0, 0)),      # x: 1 families, 2 wetness and puddles, 3 snow, 4 shelter/drain
    ]:
        param = u.CollectionVectorParameter()
        param.set_editor_property("parameter_name", key)
        param.set_editor_property("default_value", u.LinearColor(*value))
        vectors.append(param)
    mpc.set_editor_property("vector_parameters", vectors)
    u.EditorAssetLibrary.save_loaded_asset(mpc, False)
    _climate = mpc
    return mpc


def collection(mat, key, x=-1400, y=0):
    return node(mat, u.MaterialExpressionCollectionParameter, x, y, collection=climate(), parameter_name=key)


def climate_pins(mat, x=-1400, y=600):
    return {k: collection(mat, k, x, y + 60 * i) for i, k in enumerate(["Air", "Air2", "Ground", "Wind", "Sun", "Debug"])}


# Small helpers every custom node can declare once. Member functions of a local struct are the
# portable way to share code inside one Custom expression.
LIB = """
struct FLib
{
    // Sine-free hash on a wrapped lattice: stable at any distance from the origin.
    float H(float2 p)
    {
        p = p - floor(p / 289.0) * 289.0;
        float3 q = frac(float3(p.xyx) * 0.1031);
        q += dot(q, q.yzx + 33.33);
        return frac((q.x + q.y) * q.z);
    }
    float N(float2 p)
    {
        float2 i = floor(p), f = frac(p);
        f = f * f * (3 - 2 * f);
        return lerp(lerp(H(i), H(i + float2(1, 0)), f.x), lerp(H(i + float2(0, 1)), H(i + 1), f.x), f.y);
    }
    float F(float2 p) { return N(p) * 0.55 + N(p * 2.13 + 17.1) * 0.3 + N(p * 4.7 + 3.3) * 0.15; }
    // Rain rings in a 22 cm lattice. Returns the slope of the water surface.
    float2 Rings(float2 p, float t, float amount)
    {
        float2 g = 0;
        float2 cell = floor(p / 22.0);
        for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++)
        {
            float2 c = cell + float2(x, y);
            float h = H(c);
            if (h > amount) continue;
            float2 centre = (c + float2(H(c + 7.3), H(c + 3.1))) * 22.0;
            float age = frac(t * 0.9 + h * 13.0);
            float2 d = p - centre;
            float r = length(d) + 1e-3;
            float ring = r - age * 26.0;
            float w = exp(-ring * ring * 0.08) * (1 - age) * (1 - age);
            g += d / r * sin(ring * 1.4) * w;
        }
        return g;
    }
};
FLib L;
"""

# Physical identity per family:
#   x porosity (how dark and glossy water makes it), y dry roughness, z snow grip, w macro variation
FAMILY_TABLE = """
const float4 K[16] = {
    float4(0.45, 0.85, 0.6, 0.15),  // painted
    float4(0.70, 0.92, 1.0, 1.00),  // grass ground
    float4(1.00, 0.97, 1.0, 0.70),  // soil and trail
    float4(0.80, 0.80, 0.9, 0.25),  // wood
    float4(0.50, 0.88, 0.8, 0.45),  // stone
    float4(0.60, 0.75, 1.0, 0.20),  // roof
    float4(0.40, 0.90, 0.3, 0.12),  // plaster
    float4(0.00, 0.80, 1.0, 0.10),  // snowcap
    float4(0.55, 0.85, 0.8, 0.70),  // foliage
    float4(0.75, 0.93, 0.4, 0.20),  // bark
    float4(0.10, 0.40, 0.3, 0.00),  // metal
    float4(0.00, 0.20, 0.0, 0.00),  // glass
    float4(1.00, 0.70, 0.0, 0.40),  // stream bed
    float4(0.30, 0.90, 1.0, 0.35),  // mountain
    float4(0.60, 0.95, 0.5, 0.10),  // cloth
    float4(0.00, 0.80, 0.0, 0.00),  // deco
};
"""

SURFACE = LIB + FAMILY_TABLE + """
int fam = clamp((int)floor(S.x * 16 + 0.5), 0, 15);
float4 k = K[fam];
float shelter = saturate(S.y);
float drain = D.x;
float contact = D.y;
float3 c = C;
float rain = Air.y, cloud = Air.x;

// Where a mesh blends from turf (family 1) to trail (family 2), tear the soft blend into a ragged edge.
float worn = S.x * 16 - 1.25;
if (worn > 0.02 && worn < 0.98)
{
    float ragged = worn + (L.N(P.xy * 0.031 + 7.0) - 0.5) * 0.5 + (L.N(P.xy * 0.11 + 19.0) - 0.5) * 0.4;
    float blur = 0.05 + fwidth(worn) * 1.5;
    float torn = smoothstep(0.4 - blur, 0.4 + blur, ragged);
    c = saturate(c + (torn - worn) * float3(0.24, -0.06, 0.07));
    fam = torn > 0.5 ? 2 : 1;
    k = K[fam];
}

// Hillside- and clump-scale variation in value and temperature breaks repetition without noise.
float macro = L.F(P.xy * 0.00042) - 0.5;
float clump = L.N(P.xy * 0.0065 + 41.0) - 0.5;
c *= 1 + k.w * (macro * 0.26 + clump * 0.12);
c = lerp(c, c * float3(1.07, 1.0, 0.88), k.w * saturate(macro * 2.2));
// Keep the meadow lush but never acid: pull the loudest greens and yellows toward their value.
float lum = dot(c, float3(0.3, 0.59, 0.11));
if (fam == 1 || fam == 8) c = lerp(lum.xxx, c, 0.86) * lerp(1.0, 0.78, cloud);
// Ground grain: faint turf mottling and a finer, grittier tooth on soil and trail, in place of a
// texture. Smooth noise only, so it never shimmers at riding distance.
if (fam == 1 || fam == 2)
{
    float tuft = L.N(P.xy * 0.011 + 23.0) - 0.5;
    float grit = L.N(P.xy * (fam == 2 ? 0.09 : 0.045) + 61.0) - 0.5;
    c *= 1 + tuft * 0.1 + grit * (fam == 2 ? 0.14 : 0.08);
}

// Timber: directional grain along the face's long edge, darker end grain.
if (fam == 3 || fam == 9)
{
    float grain = L.N(float2(G.x * 2.2, G.y * 46.0)) * 0.7 + L.N(float2(G.x * 0.6, G.y * 13.0)) * 0.3;
    c *= 0.9 + grain * 0.2;
}
// Stone: each broad facet takes its own mineral tone; damp seams grow moss.
float moss = 0;
if (fam == 4 || fam == 13)
{
    float facet = L.H(floor(N.xy * 5.0 + N.z * 3.0) + floor(P.xy / 400.0));
    c *= 0.9 + facet * 0.2;
    c = lerp(c, c * float3(0.96, 0.98, 1.05), facet);
}
if (fam == 4)
{
    float seam = saturate(N.z * 0.8 + 0.2) * saturate(1 - N.z) * 1.6;
    moss = saturate((L.F(P.xy * 0.02 + P.z * 0.01) - 0.52) * 4.0) * seam * saturate(0.35 + shelter + contact);
    c = lerp(c, float3(0.11, 0.2, 0.05), moss * 0.8);
}

// Water: rain wets what it can reach. Sheltered and downward faces stay dry longer; a raised crown
// sheds water and dries first after the rain stops.
float open = saturate(N.z * 0.5 + 0.6) * (1 - shelter * 0.85);
float wet = saturate(Gr.x * 1.15 - max(drain - 0.5, 0) * (1 - rain) * 0.9) * open * k.x;
// A dark band just above a waterline: banks, stones and posts that the current splashes.
// Turf roots above the band stay green.
if (WL.w > 0 && fam != 1 && P.x > WL.x && P.x < WL.y)
    wet = max(wet, saturate(1 - abs(P.z - WL.z - 1.0) / 9.0) * max(k.x, 0.5));
if (fam == 12) wet = 1;
float puddle = 0;
if (fam == 1 || fam == 2)
{
    float flat = saturate((N.z - 0.94) * 20);
    float hollow = 1 - drain;
    float field = L.F(P.xy * 0.0032 + 5.0) * 0.6 + L.N(P.xy * 0.02) * 0.15 + hollow * 0.55;
    // Meadow soaks up more than the packed trail, so it only pools in its deepest hollows.
    puddle = saturate((field + Gr.y * 0.55 - (fam == 1 ? 1.25 : 1.05)) * 9.0) * flat * (1 - shelter) * step(0.02, Gr.y);
}
// Snow on exposed upward planes, more with altitude, broken by drifts. Trail crowns stay darker
// where hooves pack it down.
// Needles and boughs hold snow on gentler slopes than timber or rock.
float lean = (fam == 8) ? 0.05 : 0.3;
float up = saturate((N.z - lean) / 0.55);
float alt = saturate((P.z + 200) / 2600);
// Broad drifts (metres across) with a little wind-carved edge; full cover hides almost everything.
float drift = L.F(P.xy * 0.0022 + 3.7) * 0.75 + L.N(P.xy * 0.013 + 9.1) * 0.25;
float cover = Gr.z * k.z * (1.0 + alt * 0.5);
float snow = saturate((up * (1 - shelter) * 0.8 + drift * 0.5 + cover * 1.3 - 1.35) * 4.0) * step(0.01, cover);
if (fam == 7) snow = 1;
// Rain in the valley falls as snow on the ridges: wet weather lowers the snow line on mountains.
if (fam == 13)
{
    float snowline = lerp(2400.0, 1150.0, saturate(max(Gr.x, Gr.z * 1.5))) - drift * 350.0;
    // A mesh with raised drainage carries a higher, broken snow line that leaves steep rock bare.
    float tall = saturate((drain - 0.5) * 2.9);
    snowline += tall * (1120.0 + (L.F(P.xy * 0.0009) - 0.5) * 2600.0);
    float hold = lerp(saturate(up * 1.6 + 0.35), saturate((N.z - 0.47) * 6.5), tall);
    snow = max(snow, smoothstep(snowline - 60.0, snowline + 60.0, P.z) * hold);
}
// Seen from the saddle, pines show their undersides: frost them so a snowy wood still reads white.
float frost = (fam == 8 && N.z < 0.2) ? saturate(cover) * 0.45 : 0;
// Hooves and wheels pack the trail: its crown and ruts show through first.
if (fam == 2) snow *= lerp(1.0, 0.55, saturate(abs(drain - 0.5) * 2.4) * saturate(1.2 - Air.z));

// Wet surfaces darken and deepen; soil becomes rich and sticky.
float3 wetColor = c * lerp(1.0, 0.5, wet);
wetColor = lerp(dot(wetColor, float3(0.3, 0.59, 0.11)).xxx, wetColor, 1 + 0.25 * wet);
c = wetColor;
Rough = lerp(k.y, lerp(0.28, 0.45, fam == 1 || fam == 8), wet * 0.9);
Spec = lerp(0.12, 0.38, wet);
float3 n = N;
// Worked surfaces hold fine relief: sawn grain, furrowed bark, chipped stone and crumbed soil. It
// follows the pixel's own footprint and fades before it could shimmer.
float3 sx = ddx(P), sy = ddy(P);
float near = saturate(1.3 - max(length(sx), length(sy)) * 1.1);
if (near > 0)
{
    float3 w = abs(N);
    float2 q = w.z > max(w.x, w.y) ? P.xy : w.x > w.y ? P.yz : P.xz;
    float h = 0;
    if (fam == 3) h = L.N(float2(G.x * 2.2, G.y * 46.0)) * 0.3 + L.N(float2(G.x * 0.6, G.y * 13.0)) * 0.35;
    else if (fam == 9) h = L.N(float2(G.x * 5.0, G.y * 21.0)) * 1.3;
    else if (fam == 4 || fam == 13) h = L.N(q * 0.16) * 1.1 + L.N(q * 0.5 + 9.0) * 0.4;
    else if (fam == 5) h = L.N(float2(q.x * 0.55, q.y * 0.07)) * 0.5;
    else if (fam == 2 || fam == 12) h = L.N(P.xy * 0.13) * 0.9 + L.N(P.xy * 0.41 + 5.0) * 0.45;
    else if (fam == 6) h = L.N(q * 0.1) * 0.7;
    float3 r1 = cross(sy, N), r2 = cross(N, sx);
    float det = dot(sx, r1);
    n = normalize(max(abs(det), 1e-6) * N - near * sign(det) * (ddx(h) * r1 + ddy(h) * r2));
}
if (puddle > 0)
{
    float2 g = L.Rings(P.xy, Time, rain * 0.9) * rain;
    float3 sky = lerp(float3(0.16, 0.2, 0.26), float3(0.06, 0.07, 0.09), cloud);
    c = lerp(c, c * 0.22 + sky * 0.25, puddle);
    Rough = lerp(Rough, 0.03, puddle);
    Spec = lerp(Spec, 0.65, puddle);
    n = normalize(lerp(n, normalize(float3(-g * 0.6, 1)), puddle));
}
// Snow: powder white in sun, cooler in shade; slush in thaw is grey and glossy.
float slush = snow * Gr.x * (1 - Air.z);
float3 snowColor = lerp(float3(0.9, 0.93, 0.98), float3(0.55, 0.58, 0.6), slush * 0.8);
c = lerp(c, snowColor, snow);
c = lerp(c, float3(0.62, 0.68, 0.76), frost * (1 - snow));
Rough = lerp(Rough, lerp(0.78, 0.35, slush), snow);
Spec = lerp(Spec, 0.3, snow);
Nrm = n;
Snow = snow;
Wet = max(wet, puddle);
if (Dbg.x > 0.5)
{
    float m = Dbg.x;
    if (m < 1.5) return frac(float3(0.13, 0.37, 0.71) * fam + 0.1) * 0.8;
    if (m < 2.5) return float3(wet * 0.4, puddle, Gr.y) * 0.8;
    if (m < 3.5) return snow.xxx * 0.8;
    return float3(shelter, drain, contact) * 0.8;
}
return c;
"""

# Matte painted fill: the open sky colours the shade. Cloud brightens and neutralises it, night
# dims it toward moonlit blue, lightning lights every face at once, and windows glow at dusk.
FILL = """
float day = Sun.w;
float3 sky = lerp(float3(.040, .046, .062), float3(.052, .060, .074), saturate(Nz * .5 + .5));
sky = lerp(sky, float3(.07, .076, .085), Air.x * 0.8);
sky = lerp(float3(.008, .012, .03), sky, day);
float ao = 1 - Contact * 0.45;
float glow = A * lerp(6.5, 2.1, day);
return B * (sky * ao + Air2.w * 0.6) + C * glow;
"""


def surface(mat, waterline=None, normal_override=None):
    """Wire the shared surface into mat. Returns the dict of nodes for callers that add more."""
    color = node(mat, u.MaterialExpressionVertexColor, -1800, 0)
    normal = node(mat, u.MaterialExpressionVertexNormalWS, -1800, 150)
    position = node(mat, u.MaterialExpressionWorldPosition, -1800, 300)
    clock = node(mat, u.MaterialExpressionTime, -1800, 450)
    uvs = [node(mat, u.MaterialExpressionTextureCoordinate, -1800, 600 + 80 * i, coordinate_index=i) for i in range(3)]
    pins = climate_pins(mat)
    wl = node(mat, u.MaterialExpressionConstant4Vector, -1800, 900,
              constant=u.LinearColor(*(waterline or (0, 0, 0)), 1.0 if waterline else 0.0))
    shade = custom(
        mat,
        SURFACE,
        {"C": color, "N": normal, "P": position, "Time": clock, "G": uvs[0], "S": uvs[1], "D": uvs[2],
         "Air": pins["Air"], "Gr": pins["Ground"], "WL": wl, "Dbg": pins["Debug"]},
        y=0,
        extra=[("Rough", u.CustomMaterialOutputType.CMOT_FLOAT1), ("Spec", u.CustomMaterialOutputType.CMOT_FLOAT1),
               ("Nrm", u.CustomMaterialOutputType.CMOT_FLOAT3), ("Snow", u.CustomMaterialOutputType.CMOT_FLOAT1),
               ("Wet", u.CustomMaterialOutputType.CMOT_FLOAT1)],
    )
    wire(mat, shade, P.MP_BASE_COLOR)
    wire(mat, shade, P.MP_ROUGHNESS, "Rough")
    wire(mat, shade, P.MP_SPECULAR, "Spec")
    if normal_override is None:
        wire(mat, shade, P.MP_NORMAL, "Nrm")
    contact = node(mat, u.MaterialExpressionComponentMask, -1500, 800, r=False, g=True, b=False, a=False)
    edit.connect_material_expressions(uvs[2], "", contact, "")
    nz = node(mat, u.MaterialExpressionComponentMask, -1500, 900, r=False, g=False, b=True, a=False)
    edit.connect_material_expressions(normal, "", nz, "")
    fill = custom(
        mat, FILL,
        {"B": shade, "C": color, "A": (color, "A"), "Nz": nz, "Contact": contact, "Air": pins["Air"],
         "Air2": pins["Air2"], "Sun": pins["Sun"]},
        y=400,
    )
    return {"color": color, "normal": normal, "position": position, "clock": clock, "uvs": uvs, "pins": pins,
            "shade": shade, "fill": fill}
