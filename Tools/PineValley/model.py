"""Build the valley in metres and export batches by collision policy."""

import bpy, random, sys
from math import sin, cos, pi
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import crossing

bpy.ops.wm.read_factory_settings(use_empty=True)
random.seed(461)
r = random.uniform
pick = random.choice
out = Path.cwd() / "build"
out.mkdir(exist_ok=True)
verts = []
faces = []
colors = []


# Surface families for the shared weather shading (Tools/Weather/shading.py FAMILY).
GRASS, SOIL, WOOD, STONE, ROOF, PLASTER, SNOWCAP, FOLIAGE, BARK, METAL, GLASS, BED, MOUNTAIN, CLOTH, DECO = (
    1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15)
PAINT_FAMILY = {
    "78a543": GRASS, "b59a6a": BED, "8d8576": BED, "a39a86": BED, "6f6a62": BED, "c2b08a": BED,
    "be8450": WOOD, "cb985d": WOOD, "d9a56b": WOOD, "663728": WOOD, "e2ad6b": WOOD, "985b38": WOOD,
    "ae7141": WOOD, "c77e42": WOOD, "9e612b": WOOD,
    "f7d495": PLASTER, "f1d89c": PLASTER, "877268": STONE, "846258": STONE, "b7381b": ROOF, "743928": ROOF,
    "a12e1c": ROOF, "ffb633": GLASS, "ffbc45": GLASS, "647b93": MOUNTAIN, "70819b": MOUNTAIN,
    "768ca2": MOUNTAIN, "f4f5ff": SNOWCAP, "453037": METAL, "374455": METAL, "493331": METAL, "dfa342": METAL,
    "a59f47": SOIL, "c79751": SOIL, "e8b775": SOIL, "dba960": SOIL, "bc8748": SOIL, "f2c688": SOIL,
    "d59a50": SOIL, "787779": STONE, "92918a": STONE, "767d76": STONE, "647679": STONE, "879193": STONE,
    "6c767a": STONE, "77d5cd": DECO, "48bdc1": DECO, "e0f6e4": DECO, "ffe5ac": CLOTH, "c44626": CLOTH,
    "163e38": FOLIAGE, "fff5df": DECO,
}
# The worn trail sheds water from its raised centre into the wheel ruts.
PAINT_DRAIN = {"dba960": 0.9, "e8b775": 0.15, "c79751": 0.35, "a59f47": 0.45, "b59a6a": 0.1, "78a543": 0.5}
FAM = None  # Overrides the paint lookup while set, e.g. BARK for trunks.
CABINS = [(17, -5), (30, 13), (-36, 6)]


def shelter_at(p, n):
    """0 open sky .. 1 fully covered: under the bridge deck, under cabin eaves."""
    x, y, z = p
    if -7.2 < x < -0.9 and abs(y) < 2.85 and z < -0.05:
        return 1.0
    for cx, cy in CABINS:
        if abs(x - cx) < 3.3 and abs(y - cy) < 3.3 and z < 3.3 and abs(n[2]) < 0.3:
            return 0.55
    return 0.0


def face(points, color, alpha=None):
    # A list paints each corner. Steep faces darken near the ground as cheap baked occlusion.
    # Each corner also records grain coordinates, surface family, shelter, drainage and contact.
    n = len(verts)
    verts.extend(points)
    faces.append(tuple(range(n, len(verts))))
    (ax, ay, az), (bx, by, bz), (cx, cy, cz) = points[:3]
    ux, uy, uz, vx, vy, vz = bx - ax, by - ay, bz - az, cx - ax, cy - ay, cz - az
    nx, ny, nz = uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx
    length = (nx * nx + ny * ny + nz * nz) ** 0.5 or 1
    steep = abs(nz) < 0.6 * length
    unit = (nx / length, ny / length, nz / length)
    # Grain runs along the longest edge of the face, in metres from its first corner.
    edges = [(points[i], points[(i + 1) % len(points)]) for i in range(len(points))]
    a, b = max(edges, key=lambda e: sum((e[1][i] - e[0][i]) ** 2 for i in range(3)))
    du = [b[i] - a[i] for i in range(3)]
    dl = sum(d * d for d in du) ** 0.5 or 1
    du = [d / dl for d in du]
    dv = [unit[1] * du[2] - unit[2] * du[1], unit[2] * du[0] - unit[0] * du[2], unit[0] * du[1] - unit[1] * du[0]]
    for k, p in enumerate(points):
        c = color[k] if isinstance(color, list) else color
        shade = 0.66 + 0.34 * min(1, max(0, p[2]) / 0.9) if steep and AO else 1
        glow = 1 if c in ("ffbc45", "ffb633") else 0
        rel = [p[i] - points[0][i] for i in range(3)]
        fam = FAM if FAM is not None else PAINT_FAMILY.get(c, FOLIAGE if c not in ("fff5df",) else DECO)
        colors.append(
            (
                *[shade * (v / 255) ** 1.42 for v in bytes.fromhex(c)],
                glow if alpha is None else alpha[k] if isinstance(alpha, list) else alpha,
                sum(r * d for r, d in zip(rel, du)),
                sum(r * d for r, d in zip(rel, dv)),
                (fam + 0.25) / 16,
                shelter_at(p, unit),
                PAINT_DRAIN.get(c, 0.8 if fam == WOOD and unit[2] > 0.9 else 0.5),
                (1 - shade) / 0.34 if shade < 1 else 0,
            )
        )


AO = True


def export(name):
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(verts, [], faces)
    layers = [mesh.uv_layers.new(name=n) for n in ("Grain", "Surface", "Drain")]
    for poly in mesh.polygons:
        for index in poly.loop_indices:
            data = colors[mesh.loops[index].vertex_index]
            layers[0].data[index].uv = data[4:6]
            # Unreal's FBX import flips V, so store 1 - V for the channels the shaders read.
            layers[1].data[index].uv = (data[6], 1 - data[7])
            layers[2].data[index].uv = (data[8], 1 - data[9])
    attr = mesh.color_attributes.new(name="Paint", type="BYTE_COLOR", domain="CORNER")
    for a, c in zip(attr.data, colors):
        a.color_srgb = c[:4]
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.collection.objects.link(obj)
    bpy.ops.object.select_all(action="DESELECT")
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    bpy.ops.export_scene.fbx(
        filepath=str(out / (name + ".fbx")),
        use_selection=True,
        mesh_smooth_type="FACE",
        axis_forward="-Y",
        axis_up="Z",
    )
    verts.clear()
    faces.clear()
    colors.clear()


def strip(a, b, c):
    for i in range(len(a)):
        face([a[i - 1], a[i], b[i], b[i - 1]], c)


def block(x, y, z, w, d, h, c, tilt=0):
    def ring(k):
        return [
            (
                x + i * w / 2,
                y + j * d / 2 * cos(tilt) - k * sin(tilt),
                z + k * cos(tilt) + j * d / 2 * sin(tilt),
            )
            for i, j in [(-1, -1), (1, -1), (1, 1), (-1, 1)]
        ]

    a, b = ring(-h / 2), ring(h / 2)
    strip(a, b, c)
    face(a[::-1], c)
    face(b, c)


def taper(x, y, z, w, t, h, c, n=7, rough=0.1, emit=True):
    angles = [2 * pi * i / n for i in range(n)]

    def ring(rad, z):
        return [
            (
                x + rad * cos(a) * r(1 - rough, 1 + rough),
                y + rad * sin(a) * r(1 - rough, 1 + rough),
                z,
            )
            for a in angles
        ]

    a, b = ring(w, z), ring(t, z + h)
    if emit:
        strip(a, b, c)
        face(a[::-1], c)
        face(b, c)


def path(x):
    return 0 if x < 4 else 6 * sin((x - 4) * 0.095) ** 2


def trail_sign(x, y, text, width, color):
    z = 1.53
    block(x, y, 0.77, 0.14, 0.14, 1.54, wood)
    block(x, y, z, width, 0.13, 0.42, "663728")
    block(x, y + 0.052, z - 0.17, width - 0.08, 0.035, 0.039, color)
    # Bake the painted letters into the board batch, facing the rider coming from the fork.
    font = bpy.data.curves.new(text, "FONT")
    font.body = text
    font.align_x = "CENTER"
    font.size = 0.29
    label = bpy.data.objects.new(text, font)
    bpy.context.collection.objects.link(label)
    mesh = label.to_mesh()
    for poly in mesh.polygons:
        face([(x - mesh.vertices[i].co.x, y + 0.071, z - 0.073 + mesh.vertices[i].co.y)
              for i in poly.vertices], "ffe5ac")
    label.to_mesh_clear()
    bpy.data.objects.remove(label, do_unlink=True)
    bpy.data.curves.remove(font)


wood = "663728"
# Stepped banks leave a channel under the deck and a cut for the lower ford.
for x, outside in [(-39, -40), (31, 32.5)]:
    for start, end in [(-65, -16), (-8, 65)]:
        block(x, (start + end) / 2, -1, 64, end - start, 2, "78a543")
    inner = -10 if x < 0 else 2
    block(outside, -12, -1, 2 * abs(inner - outside), 8, 2, "78a543")
block(-4, 0, -1.5, 6, 130, 2, "b59a6a")
crossing.draw_ford(face)
crossing.draw_high_span(face, block)
# Pebbles use their own draws so the forest keeps its layout.
state = random.getstate()
random.seed(17)
for i in range(260):
    taper(r(-6.9, -1.1), r(-64, 64), -0.52, r(0.05, 0.2), r(0.02, 0.08), r(0.03, 0.09),
          pick(["8d8576", "a39a86", "6f6a62", "c2b08a"]), 5, 0.25)
random.setstate(state)
for i in range(22):
    block(
        -7.15 + i * 0.30,
        0,
        -0.08,
        0.296,
        5.6,
        0.20,
        pick(["be8450", "cb985d", "d9a56b"]),
    )
for s in [-1, 1]:
    for i in range(5):
        x = -7 + i * 1.5
        block(x, s * 2.65, 0.5, 0.25, 0.25, 1.45, wood)
        block(x, s * 2.65, 1.23, 0.31, 0.31, 0.09, "e2ad6b")
    for z in [0.44, 0.95]:
        block(-4, s * 2.65, z, 6.4, 0.15, 0.14, "985b38")
    for i in range(6):
        block(-12 - i * 2, s * 3.7, 0.5, 0.17, 0.17, 1.15, wood)
    for z in [0.39, 0.85]:
        block(-17, s * 3.7, z, 10, 0.11, 0.13, "ae7141")
# Alpine cabins with gables, ridge caps, lit windows and chimneys.
for x, y in [(17, -5), (30, 13), (-36, 6)]:
    block(x, y, 1.6, 6, 6, 3.2, "f7d495")
    block(x, y, 0.32, 6.1, 6.1, 0.64, "877268")
    for s in [-1, 1]:
        face(
            [
                (x + s * 3, -3 * s + y, 3.2),
                (x + s * 3, 3 * s + y, 3.2),
                (x + s * 3, y, 5.45),
            ],
            "c77e42",
        )
        block(x, y + s * 1.75, 4.15, 7, 4.48, 0.26, "b7381b", -s * 0.644)
        for j in [-2.85, -0.85, 0.85, 2.85]:
            block(x + s * 3, y + j, 1.63, 0.24, 0.19, 3.26, wood)
        block(x + s * 3, y, 1.15, 0.14, 1.45, 2.3, wood)
        for j in [-1.85, 1.85]:
            block(x + s * 3, y + j, 1.8, 0.16, 1.29, 1.44, wood)
            for k in [-1, 1]:
                block(x + s * 3.1, y + j + k * 0.275, 1.8, 0.08, 0.44, 1.15, "ffb633")
        block(x + s * 3, y, 3.14, 0.21, 6.1, 0.22, wood)
    block(x, y, 5.52, 7, 0.24, 0.22, "743928")
    block(x + 1.5, y + 1, 5, 0.75, 0.75, 2.6, "846258")
    block(x + 1.5, y + 1, 6.32, 0.91, 0.91, 0.21, wood)
trees = []
for i in range(640):
    x, y = r(-60, 55), r(-53, 53)
    if (
        abs(y - path(x)) < r(5, 9)
        or -9 < x < 1
        or any(
            abs(x - a) < 5 and abs(y - b) < 5 for a, b in [(17, -5), (30, 13), (-36, 6)]
        )
    ):
        continue
    h = r(4, 12)
    clear = not crossing.near_route(x, y, 4.2)
    FAM = BARK
    taper(x, y, -0.1, h * 0.036, h * 0.018, h * 0.66, wood, emit=clear)
    FAM = None
    trees.append((x, y, h, clear))
# Broken snow lines follow the same ridges as the rock below.
for i in range(32):
    a = i * 2 * pi / 32
    x, y = 91 * cos(a), 91 * sin(a)
    height = r(13, 29)
    peak = (x + r(-7, 7), y + r(-7, 7), height)
    foot = []
    snow = []
    for j in range(11):
        b = j * 2 * pi / 11
        p = (x + r(21, 36) * cos(b), y + r(21, 36) * sin(b), -4)
        foot.append(p)
        fraction = r(0.48, 0.82)
        snow.append(tuple(v + (w - v) * fraction for v, w in zip(p, peak)))
    for j in range(11):
        face(
            [foot[j - 1], foot[j], snow[j], snow[j - 1]],
            pick(["647b93", "70819b", "768ca2"]),
        )
        face([snow[j - 1], snow[j], peak], "f4f5ff")
# Tall bridge lights mark both approaches.
for x in [-7, -1]:
    for s in [-1, 1]:
        y = s * 2.65
        block(x, y, 1.65, 0.18, 0.18, 1.0, wood)
        block(x, y, 2.14, 0.44, 0.44, 0.09, "453037")
        block(x, y, 2.42, 0.32, 0.32, 0.51, "ffbc45")
        for i in [-0.16, 0.16]:
            for j in [-0.16, 0.16]:
                block(x + i, y + j, 2.42, 0.042, 0.042, 0.52, "493331")
        taper(x, y, 2.68, 0.42, 0.08, 0.27, "374455", 6)
        taper(x, y, 2.95, 0.075, 0.03, 0.16, "dfa342")
# Frame the entrance with a pair of old firs.
for x, y, h in [(-17, 5.6, 13), (-15, -5.9, 12), (-11, 6.3, 8), (-7.8, -6.1, 9)]:
    FAM = BARK
    taper(x, y, -0.1, 0.41, 0.14, h * 0.7, wood)
    FAM = None
    trees.append((x, y, h, True))
# The fork is framed with painted markers and the high span with two lamp posts.
state = random.getstate()
for x, y, color in [(-12.25, -2.45, "dfa342"), (-7.1, -9.5, "77d5cd"),
                    (5.1, -6.3, "77d5cd"), (-16.5, -10.8, "dfa342"),
                    (8.7, -12, "dfa342"), (-8.45, -29.15, "dfa342"), (0.5, -24.85, "dfa342")]:
    z = crossing.high_deck(x) if y < -24 else 0
    block(x, y, z + 0.76, 0.16, 0.16, 1.52, wood)
    block(x, y, z + 1.13, 0.33, 0.33, 0.11, color)
    block(x, y, z + 1.45, 0.25, 0.25, 0.31, "ffbc45")
    taper(x, y, z + 1.61, 0.31, 0.07, 0.19, "374455", 6, 0.03)
trail_sign(-8.55, -8.05, "FORD", 1.06, "77d5cd")
trail_sign(-15.55, -11.05, "HIGH TRAIL", 1.77, "dfa342")
random.setstate(state)
# A mill above the hairpin gives the rider a bearing from either bank.
state = random.getstate()
taper(22, 0.6, 0, 2.5, 1.54, 8.6, "f1d89c", 12, 0.02)
for z, w in [(0, 2.57), (5.6, 2.12), (8.5, 1.89)]:
    taper(22, 0.6, z, w, w, 0.26, wood, 12, 0)
taper(22, 0.6, 8.74, 2.1, 0.15, 2.35, "a12e1c", 12, 0.03)
block(19.76, 0.6, 1.2, 0.6, 1.48, 2.4, wood)
block(19.6, 0.6, 7.65, 2.5, 0.48, 0.48, wood)
export("Valley")
for j in range(4):
    angle = 0.62 + j * pi / 2

    def sail(radius, offset, length, width, depth, color):
        y = 0.6 + radius * cos(angle) - offset * sin(angle)
        z = 7.65 + radius * sin(angle) + offset * cos(angle)
        block(depth, y, z, 0.12, length, width, color, angle)

    sail(2.52, 0, 5.04, 0.17, 18.35, wood)
    sail(3.18, 0.57, 3.52, 0.93, 18.42, "ffe5ac")
    sail(4.75, 0.57, 0.29, 0.93, 18.32, "c44626")
    for radius in [1.45, 2.3, 3.15, 4, 4.92]:
        sail(radius, 0.56, 0.064, 1.08, 18.28, "9e612b")
random.setstate(state)
export("Sails")


def crown(x, y, z, w, h, color, emit=True):
    # Alternate tips and recesses in each whorl. Dark undersides catch the low sun.
    rim = []
    for i in range(16):
        a = pi * i / 8 + r(-0.065, 0.065)
        rad = w * (r(0.86, 1.12) if i % 2 else r(0.53, 0.72))
        rim.append(
            (
                x + rad * cos(a),
                y + rad * sin(a),
                z + h * (r(-0.08, 0.07) if i % 2 else r(0.1, 0.21)),
            )
        )
    tip = (x + w * 0.08, y - w * 0.06, z + h)
    if emit:
        for i in range(16):
            face([rim[i - 1], rim[i], tip], color)
            face([rim[i], rim[i - 1], (x, y, z + 0.13 * h)], "163e38")


def clump(x, y, z, w, h, c, emit=True):
    taper(x, y, z, w * 0.65, w, h * 0.54, c, 7, 0.18, emit)
    taper(x, y, z + h * 0.5, w, w * 0.36, h * 0.5, c, 7, 0.16, emit)


for x, y, h, emit in trees:
    if (x in [-11, -7.8]) or (abs(y) > 10 and r(0, 1) < 0.09):
        for j in range(8):
            a = j * 2.4
            clump(
                x + h * 0.14 * cos(a),
                y + h * 0.14 * sin(a),
                h * (0.36 + j * 0.05),
                h * 0.17,
                h * 0.28,
                pick(["e99424", "e77718", "f8be32", "f3ab22"]),
                emit,
            )
        continue
    palette = pick(
        [
            ["144b43", "196052", "237960", "388e68"],
            ["204f38", "2a623b", "417e46", "6b9845"],
            ["163b3e", "194d4a", "27665d", "328272"],
        ]
    )
    for j, c in enumerate(palette):
        crown(x, y, h * (0.25 + j * 0.145), h * (0.215 - 0.032 * j), h * 0.355, c, emit)


# Save crowns separately while the ground geometry is generated.
crowns = verts, faces, colors
verts, faces, colors = [], [], []


# Worn wheel tracks with an irregular grassy shoulder.
def edge(t, i):
    widths = [-2.25, -1.85, -1.28, -0.71, 0.71, 1.28, 1.85, 2.25]
    return (
        t,
        path(t) + widths[i] + (0.22 if i in (0, 7) else 0.085) * sin(3 * t + i),
        0.014,
    )


for x in range(-65, 60):
    if -7 <= x < -1:
        continue
    for i, c in enumerate(
        ["a59f47", "c79751", "e8b775", "dba960", "e8b775", "c79751", "a59f47"]
    ):
        face([edge(x, i), edge(x + 1, i), edge(x + 1, i + 1), edge(x, i + 1)], c)
for route, high in [(crossing.FORD, False), (crossing.HIGH, True)]:
    crossing.draw_trail(face, route, high)
for i in range(950):
    x = r(-32, 38)
    if -7.2 < x < -0.9:
        continue
    y = path(x) + r(-2, 2)
    w = r(0.016, 0.073)
    taper(
        x,
        y,
        0.015,
        w,
        w * 0.6,
        r(0.005, 0.022),
        pick(["bc8748", "f2c688", "d59a50"]),
        5,
    )

ground = verts, faces, colors
verts, faces, colors = crowns
# Swathes of wildflowers leave the centre of the trail open.
for i in range(490):
    x = r(-33, 39)
    s = pick([-1, 1])
    y = path(x) + s * r(2.9, 11)
    if -8 < x < 0:
        continue
    flower = pick(["ffc42c", "ffd447", "fcf3ce", "ae78ee", "ff6941"])
    for j in range(11):
        a, b = x + r(-0.75, 0.75), y + r(-0.59, 0.59)
        h = r(0.13, 0.45)
        for k in range(3):
            dx = r(-0.14, 0.14)
            face(
                [
                    (a - 0.065, b + 0.04 * k, 0),
                    (a + 0.065, b + 0.04 * k, 0),
                    (a + dx, b + 0.15, h),
                ],
                pick(["50852b", "95b52f", "bbc534"]),
            )
            face([(a, b - 0.07, 0), (a + dx, b + 0.15, h), (a, b + 0.07, 0)], "86aa38")
        if j % 3 == 0:
            taper(a + dx, b + 0.15, h - 0.05, 0.035, 0.091, 0.078, flower, 5)
            taper(a + dx, b + 0.15, h + 0.028, 0.09, 0.028, 0.047, flower, 5)
    if i % 4 == 0:
        foliage = verts, faces, colors
        verts, faces, colors = ground
        w = r(0.19, 0.65)
        clump(x, y, -0.08, w, w * 0.83, pick(["787779", "92918a", "767d76"]),
              not crossing.near_route(x, y, 2.8))
        verts, faces, colors = foliage
state = random.getstate()
random.seed(348)
# Taller bank grasses and flowers in drifts. Open gaps leave both approaches readable.
for x, y, color in [(-12.5, -17, "fcf3ce"), (-9.4, -16, "ae78ee"), (-12, -29.6, "ffd447"),
                    (-15.5, -29.7, "ae78ee"), (0.6, -15, "ffd447"), (2, -23, "fcf3ce"),
                    (4.8, -30.25, "ae78ee"), (8.5, -29.2, "ffd447"), (3, -8.3, "ae78ee")]:
    for i in range(45):
        a, b = x + r(-1.45, 1.45), y + r(-1.15, 1.15)
        if crossing.near_route(a, b, 2.05) or -7.2 < a < -0.8:
            continue
        h = r(0.16, 0.51)
        drift = r(0.08, 0.17)
        face([(a - .065, b, 0), (a + .06, b, 0), (a + drift, b + .1, h)], "95b52f")
        face([(a, b - .065, 0), (a, b + .06, 0), (a + drift, b + .1, h)], "50852b")
        if i % 3 == 0:
            taper(a + drift, b + .1, h - .035, .032, .091, .071, color, 5)
random.setstate(state)
export("Foliage")
verts, faces, colors = ground
for s in [-1, 1]:
    for j in range(180):
        y = r(-45, 45)
        if abs(y) < 3.2:
            continue
        x = -4 + s * r(2.42, 3.25)
        w = r(0.26, 0.91)
        color = pick(["647679", "879193", "6c767a"])
        clump(x, y, -0.58, w, w * 1.18, color, not crossing.near_route(x, y, 3.8))
state = random.getstate()
random.seed(881)
# The stream exposes these broad shelves under the pines. All solid pieces stay off-path.
for x, y, width, height in [(-8.8, -17.9, 1.7, 1.1), (-9.9, -18.4, 1.8, 1.5),
                           (-8, -20, 1.4, 0.9), (1.8, -17, 1.7, 1.3),
                           (2.35, -19.3, 2.05, 1.7), (0.1, -21, 1.25, 1.1),
                           (-9.9, -30.7, 2.05, 1.8), (-12.4, -31, 1.35, 1.6),
                           (2.6, -31.5, 2.1, 1.75), (4.9, -30.4, 1.6, 1.15)]:
    taper(x, y, -0.12, width, width * 0.70, height, "647679", 7, 0.23)
    taper(x, y, height - 0.13, width * 0.7, width * 0.62, 0.15, "879193", 7, 0.15)
random.setstate(state)
export("Grove")
# A repeating ten-metre stretch allows the current to wrap outside both banks.
for i in range(34):
    x, y = r(-6.7, -1.3), r(0, 10)
    width, length = r(0.04, 0.15), r(0.25, 1.65)
    paint = pick(["77d5cd", "48bdc1", "e0f6e4"])
    for tile in range(-8, 8):
        block(x, y + 10 * tile, -0.2, width, length, 0.008, paint)  # beneath the surface, seen through it
export("Current")
# Low, wide clouds at several distances, carried around the valley together.
for i in range(16):
    a = i * pi / 8
    distance = r(78, 115)
    x, y = distance * cos(a), distance * sin(a)
    z = r(17, 27)
    for j in range(6):
        w = r(4, 10)
        clump(x + r(-9, 9), y + r(-9, 9), z, w, w * r(0.33, 0.68), "fff5df")
export("Clouds")

# One translucent sheet over the channel. The material shades depth, foam and glints.
AO = False
face([(-7, -65, -0.1), (-1, -65, -0.1), (-1, 65, -0.1), (-7, 65, -0.1)], "48bdc1")
export("Water")
# A meadow tuft for instancing: dark roots and sunlit tips.
for j in range(7):
    a = j * 2 * pi / 7 + r(-0.3, 0.3)
    h, lean = r(0.22, 0.42), r(0.05, 0.14)
    bx, by = 0.05 * cos(a), 0.05 * sin(a)
    sx, sy = -0.045 * sin(a), 0.045 * cos(a)
    tip = (bx + lean * cos(a), by + lean * sin(a), h)
    face(
        [(bx - sx, by - sy, 0), (bx + sx, by + sy, 0), tip],
        ["4f8a34", "5a9638", pick(["c4dc58", "b2d24c", "d6e868"])],
    )
export("Tuft")
# Low-poly spray for hoofbeats: a droplet, a dust puff and a ripple ring.
taper(0, 0, -0.04, 0.035, 0.035, 0.08, "eafcff", 5, 0)
export("Droplet")
clump(0, 0, -0.1, 0.16, 0.2, "e3c690")
export("Puff")
for j in range(16):
    a, b = j * pi / 8, (j + 1) * pi / 8
    face(
        [(0.465 * cos(a), 0.465 * sin(a), 0), (0.5 * cos(a), 0.5 * sin(a), 0),
         (0.5 * cos(b), 0.5 * sin(b), 0), (0.465 * cos(b), 0.465 * sin(b), 0)],
        "f2fbff",
    )
export("Ring")
# Falling leaves wrap from nine metres. Alpha holds each leaf's phase for the material.
for i in range(420):
    x = r(-30, 40)
    y = path(x) + r(-14, 14)
    phase = random.random()
    a, w, l = r(0, pi), r(0.04, 0.07), r(0.07, 0.11)
    c = pick(["e98b22", "f3b12c", "d9541c", "f6c842"])
    face(
        [(x - l * cos(a), y - l * sin(a), 9), (x - w * sin(a), y + w * cos(a), 9.02),
         (x + l * cos(a), y + l * sin(a), 9), (x + w * sin(a), y - w * cos(a), 8.98)],
        c, phase,
    )
export("Leaves")
# A few birds circle the valley. Alpha marks how far each wing vertex flaps.
for i in range(7):
    a, radius, z = r(0, 2 * pi), r(24, 46), r(19, 28)
    x, y = radius * cos(a), radius * sin(a)
    tx, ty = -sin(a), cos(a)
    ox, oy = cos(a), sin(a)
    nose = (x + 0.35 * tx, y + 0.35 * ty, z)
    tail = (x - 0.3 * tx, y - 0.3 * ty, z)
    for s in [-1, 1]:
        root = (x + s * 0.08 * ox, y + s * 0.08 * oy, z + 0.02)
        tipw = (x + s * 0.75 * ox - 0.15 * tx, y + s * 0.75 * oy - 0.15 * ty, z + 0.05)
        face([nose, root, tipw], ["2d3440", "2d3440", "39414f"], [0, 0.15, 1])
        face([tipw, root, tail], ["39414f", "2d3440", "2d3440"], [1, 0.15, 0])
    face([nose, (x, y, z - 0.08), tail], "232832", 0)
export("Birds")
# Chimney smoke: twelve puffs per cabin, all modelled at the chimney mouth. Alpha holds each puff's
# phase; UV1 and UV2 hold the mouth so the Smoke material can lift, swell and carry each puff
# downwind from the right place.
for x, y in CABINS:
    mouth = (x + 1.5, y + 1, 6.5)
    for i in range(12):
        start = len(colors)
        clump(mouth[0], mouth[1], mouth[2] - 0.2, 0.32, 0.4, "e9e4dc")
        for k in range(start, len(colors)):
            # Grain unused; UV1 = mouth x, y and UV2 = mouth z (metres, Blender axes).
            colors[k] = colors[k][:3] + (i / 12.0, 0.0, 0.0, mouth[0], mouth[1], mouth[2], 0.0)
export("Smoke")
bpy.ops.wm.save_as_mainfile(filepath=str(out / "PineValley.blend"))
