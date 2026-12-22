"""The Stream material: every river and ford in the game flows with it.

A clear current that follows the channel, faster mid-stream than at the banks. The pebbled bed shows
through the shallows and deeper water absorbs colour. Foam gathers on banks and stones and rain
stipples the surface.

What moves in the water shows through the Ripples texture, which Features/WaterWake writes: slope in
xy, height in z (cm) and foam in w. RippleAt places it: the x of its first column, how far the
current has run, the y at its centre, and 1 while something writes it. Waters without a writer keep
simple rings around each wading horse.

import_scene.py calls build(). Run Tools/PineValley/rebuild-stream.sh to rebuild only this material.
"""

import sys
from pathlib import Path

import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Weather"))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "StreamFord"))
import shading as sh  # noqa: E402
from apply_flow import apply_stream_flow  # noqa: E402

P = u.MaterialProperty
FLOAT = u.CustomMaterialOutputType.CMOT_FLOAT1
PATH = "/Game/Features/PineValley/Stream"
STILL = "/Game/Features/WaterWake/Still"
PROPS = dict(
    blend_mode=u.BlendMode.BLEND_TRANSLUCENT,
    translucency_lighting_mode=u.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING,
    tangent_space_normal=False,
)
# The patch of water that Ripples covers. Keep in step with Features/WaterWake/Ripples.h.
ACROSS, ALONG = 144 * 6.5, 256 * 6.5

FLOW = sh.LIB + """
float d = max(D, 0);
float across = saturate(1 - abs(P.x + 400) / 300.0);
// One speed for the whole sheet. A slower edge would shear the pattern without limit.
float speed = 130.0;
float2 q = float2(P.x * 0.024, (P.y - T * speed) * 0.016);
// Broad swells from one smooth octave; finer detail is added near the eye only (see the normal).
float n0 = L.N(q);
float e = 0.04;
float2 slope = float2(L.N(q + float2(e, 0)) - n0, L.N(q + float2(0, e)) - n0) / e * float2(0.024, 0.016) * 22.0;
// Gentle, broad swells: a stylized current, not brushed metal at grazing angles.
slope *= (0.5 + 0.5 * across) * 0.38;
float edge = 1 - saturate(d / 22.0);
float streak = L.N(float2(P.x * 0.06, (P.y - T * speed) * 0.006)) * 0.6 + L.N(q * 2.7) * 0.4;
float foam = saturate((edge * 0.95 + streak * 0.95 - 1.0 + Air.y * 0.08) * 5.0) * 0.85;
// Water broken by hooves is white where it was struck, tears into flecks and drifts away with the current.
float2 fq = float2(P.x, P.y - T * speed);
float fleck = L.N(fq * 0.10 + 3.0) * 0.55 + L.N(fq * 0.27 + 11.0) * 0.45;
foam = max(foam, smoothstep(0.0, 0.14, Rip.w - 0.12 - fleck * 0.95) * 0.9);
"""


def still():
    """Calm water: what Ripples holds until something writes it."""
    assets = u.EditorAssetLibrary
    if assets.does_asset_exist(STILL):
        return assets.load_asset(STILL)
    import struct
    import zlib

    size = 4
    rows = (b"\0" + b"\0\0\0\0" * size) * size
    chunk = lambda kind, data: struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    folder, name = STILL.rsplit("/", 1)
    png = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir())) / "build" / (name + ".png")
    png.parent.mkdir(exist_ok=True)
    png.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0))
                    + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))
    task = u.AssetImportTask()
    for key, value in dict(filename=str(png), destination_path=folder, destination_name=name, automated=True,
                           save=False, factory=u.TextureFactory()).items():
        task.set_editor_property(key, value)
    u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = assets.load_asset(STILL)
    assert texture, "could not make " + STILL
    for key, value in dict(srgb=False, compression_settings=u.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP,
                           mip_gen_settings=u.TextureMipGenSettings.TMGS_NO_MIPMAPS).items():
        texture.set_editor_property(key, value)
    assert assets.save_loaded_asset(texture, False)
    return texture


def ripples(water, position, place):
    """What moves in the water here: slope xy, height z, foam w. Calm outside the patch."""
    uv = sh.custom(water, "return float2((P.x - At.x) / %.1f, (P.y - At.y) / %.1f);" % (ACROSS, ALONG),
                   {"P": position, "At": place}, u.CustomMaterialOutputType.CMOT_FLOAT2, x=-1000, y=1300)
    field = sh.node(water, u.MaterialExpressionTextureSampleParameter2D, -800, 1300, parameter_name="Ripples",
                    texture=still(), sampler_type=u.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    assert sh.edit.connect_material_expressions(uv, "", field, "UVs")
    return sh.custom(water, """
float2 off = float2(P.x - At.x, abs(P.y - At.z));
return S * (At.w > 0 && off.x > 0 && off.x < %.1f && off.y < %.1f);
""" % (ACROSS, ALONG / 2 - 13), {"S": (field, "RGBA"), "P": position, "At": place},
                     u.CustomMaterialOutputType.CMOT_FLOAT4, x=-600, y=1300)


def build(water, weather):
    """Wire the stream. weather is Pine Valley's Weather collection, which holds Hoof0-3."""
    def hoof(i):
        return sh.node(water, u.MaterialExpressionCollectionParameter, -1200, 900 + 60 * i, collection=weather,
                       parameter_name="Hoof%d" % i)

    place = (sh.node(water, u.MaterialExpressionVectorParameter, -1200, 1400, parameter_name="RippleAt",
                     default_value=u.LinearColor(0, 0, 0, 0)), "RGBA")
    depth = sh.node(water, u.MaterialExpressionSubtract, -900, 0)
    sh.edit.connect_material_expressions(
        sh.node(water, u.MaterialExpressionSceneDepth, -1200, -60), "", depth, "A"
    )
    sh.edit.connect_material_expressions(
        sh.node(water, u.MaterialExpressionPixelDepth, -1200, 60), "", depth, "B"
    )
    position = sh.node(water, u.MaterialExpressionWorldPosition, -1200, 200)
    clock = sh.node(water, u.MaterialExpressionTime, -1200, 320)
    view = sh.node(water, u.MaterialExpressionCameraVectorWS, -1200, 440)
    cp = sh.climate_pins(water, -1200, 560)
    pins = {"D": depth, "P": position, "T": clock, "V": view, "Air": cp["Air"], "Rip": ripples(water, position, place)}
    sh.wire(
        water,
        sh.custom(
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
// A crest is thin and lets light through. A hollow looks deeper.
c *= 1 - 0.42 * smoothstep(0.03, 0.6, -Rip.z);
c = lerp(c, float3(.60, .92, .90), (smoothstep(0.05, 0.3, Rip.z) * 0.45 + smoothstep(0.4, 1.4, Rip.z) * 0.4) * (1 - Air.x * 0.4));
return lerp(c, float3(1, 1, 1), foam);
""",
            pins,
        ),
        P.MP_BASE_COLOR,
    )
    sh.wire(
        water,
        sh.custom(
            water,
            FLOW + """
// At grazing angles the surface mirrors the sky and hides the bed, as real water does.
float fresnel = pow(1 - saturate(abs(V.z)), 5);
return max(max(lerp(0.32, 0.9, saturate(d / 70.0)), foam), fresnel * 0.95);""",
            pins,
            FLOAT,
            y=150,
        ),
        P.MP_OPACITY,
    )
    npins = dict(pins)
    npins.update({"H%d" % i: hoof(i) for i in range(4)})
    npins["At"] = place
    npins["Cam"] = sh.node(water, u.MaterialExpressionCameraPositionWS, -1200, 1200)
    sh.wire(
        water,
        sh.custom(
            water,
            FLOW
            + """
float2 g = slope;
g += L.Rings(P.xy, T, Air.y * 0.9) * Air.y * 1.4;
g += Rip.xy * 4.0;
// Without a ripple field, rings spread from every horse standing in the water and drift downstream.
float4 H[4] = {H0, H1, H2, H3};
for (int i = 0; i < 4; i++)
{
    if (H[i].w <= 0 || H[i].z > -12 || At.w > 0) continue;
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
    sh.wire(water, sh.custom(water, "return 0.05 + Air.y * 0.12 + saturate(length(P - Cam) / 4000.0) * 0.12;",
                       {"Air": cp["Air"], "P": position, "Cam": npins["Cam"]}, FLOAT, y=450), P.MP_ROUGHNESS)
    sh.wire(water, sh.const(water, 0.9, -300, 510), P.MP_SPECULAR)
    sh.wire(water, sh.const(water, 1.03, -300, 570), P.MP_REFRACTION)
    apply_stream_flow(water)


def rebuild():
    assets = u.EditorAssetLibrary
    assert not assets.does_asset_exist(PATH), PATH + " still exists; run Tools/PineValley/rebuild-stream.sh"
    folder, name = PATH.rsplit("/", 1)
    water = u.AssetToolsHelpers.get_asset_tools().create_asset(name, folder, u.Material, u.MaterialFactoryNew())
    for key, value in PROPS.items():
        water.set_editor_property(key, value)
    build(water, assets.load_asset("/Game/Features/PineValley/Weather"))
    assert assets.save_loaded_asset(water, False)
    u.log("rebuilt " + PATH)


if __name__ == "__main__":
    rebuild()
