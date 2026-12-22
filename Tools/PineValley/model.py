"""Build the valley in metres and export batches by collision policy."""

import bpy, bmesh, random, sys
from math import sin, cos, pi, hypot
from pathlib import Path
from mathutils import Vector, noise
from mathutils.geometry import delaunay_2d_cdt

sys.path.insert(0, str(Path(__file__).resolve().parent))
import crossing
import ground as land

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
    "a12e1c": ROOF, "ffb633": GLASS, "ffbc45": GLASS, "ffca72": GLASS, "f9791f": GLASS, "647b93": MOUNTAIN, "70819b": MOUNTAIN,
    "768ca2": MOUNTAIN, "f4f5ff": SNOWCAP, "453037": METAL, "374455": METAL, "493331": METAL, "dfa342": METAL,
    "a59f47": SOIL, "c79751": SOIL, "e8b775": SOIL, "dba960": SOIL, "bc8748": SOIL, "f2c688": SOIL,
    "d59a50": SOIL, "787779": STONE, "92918a": STONE, "767d76": STONE, "647679": STONE, "879193": STONE,
    "6c767a": STONE, "a89a84": STONE, "9a8f80": STONE, "b5a78c": STONE, "8f877c": STONE, "a39479": STONE, "77d5cd": DECO, "48bdc1": DECO, "e0f6e4": DECO, "ffe5ac": CLOTH, "c44626": CLOTH,
    "163e38": FOLIAGE, "fff5df": DECO,
}
# The worn trail sheds water from its raised centre into the wheel ruts.
PAINT_DRAIN = {"dba960": 0.9, "e8b775": 0.15, "c79751": 0.35, "a59f47": 0.45, "b59a6a": 0.1, "78a543": 0.5}
FAM = None  # Overrides the paint lookup while set, e.g. BARK for trunks.
CABINS = [(17, -5), (30, 13), (-36, 6)]


def family_of(c, default):
    return PAINT_FAMILY.get(c, default) if isinstance(c, str) else default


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
    if alpha is None and isinstance(color, str) and color in ("ffbc45", "ffb633"):
        # Panes burn brightest at the flame and fall to amber at the frame.
        middle = tuple(sum(p[i] for p in points) / len(points) for i in range(3))
        for k, p in enumerate(points):
            face([p, points[(k + 1) % len(points)], middle], ["f9791f", "f9791f", "ffca72"], [0.4, 0.4, 1.0])
        return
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
        shade = 0.66 + 0.34 * min(1, max(0, p[2] - BASE) / 0.9) if steep and AO else 1
        rel = [p[i] - points[0][i] for i in range(3)]
        fam = FAM if FAM is not None else family_of(c, FOLIAGE)
        colors.append(
            (
                *[shade * (v / 255) ** 1.42 for v in rgb(c)],
                0 if alpha is None else alpha[k] if isinstance(alpha, list) else alpha,
                sum(r * d for r, d in zip(rel, du)),
                sum(r * d for r, d in zip(rel, dv)),
                (fam + 0.25) / 16,
                shelter_at(p, unit),
                PAINT_DRAIN.get(c if isinstance(c, str) else None, 0.8 if fam == WOOD and unit[2] > 0.9 else 0.5),
                (1 - shade) / 0.34 if shade < 1 else 0,
            )
        )


AO = True
BASE = 0  # Ground height under the piece being built, so its contact shade starts at its own foot.


def rgb(c):
    return bytes.fromhex(c) if isinstance(c, str) else c


def mix(a, b, t):
    t = max(0, min(1, t))
    return tuple(p + (q - p) * t for p, q in zip(rgb(a), rgb(b)))


def tint(c, amount):
    """The same paint, a little lighter or darker: handmade pieces never match exactly."""
    return tuple(min(255, max(0, v * (1 + amount))) for v in rgb(c))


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


def block(x, y, z, w, d, h, c, tilt=0, bevel=None):
    """A box whose edges are planed off, so timber and masonry catch a thin line of light."""
    def at(i, j, k):
        return (x + i, y + j * cos(tilt) - k * sin(tilt), z + k * cos(tilt) + j * sin(tilt))

    half = (w / 2, d / 2, h / 2)
    b = min(0.035, min(w, d, h) * 0.17) if bevel is None else bevel
    fam = family_of(c, FOLIAGE)
    global FAM
    keep = FAM
    if FAM is None:
        FAM = fam
    if min(w, d, h) < 0.07 or b <= 0:
        corner = {(i, j, k): at(i * half[0], j * half[1], k * half[2]) for i in (-1, 1) for j in (-1, 1) for k in (-1, 1)}
        for axis in range(3):
            for s in (-1, 1):
                ring = []
                for u, v in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
                    q = [0, 0, 0]
                    q[axis], q[(axis + 1) % 3], q[(axis + 2) % 3] = s, u, v
                    ring.append(corner[tuple(q)])
                face(ring if s > 0 else ring[::-1], c)
        FAM = keep
        return

    # Three points around every corner, each inset along two axes.
    def point(sign, axis):
        return at(*[sign[i] * (half[i] if i == axis else half[i] - b) for i in range(3)])

    edge = tint(c, 0.13)
    for axis in range(3):
        u, v = (axis + 1) % 3, (axis + 2) % 3
        for s in (-1, 1):
            ring = []
            for a, e in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
                q = [0, 0, 0]
                q[axis], q[u], q[v] = s, a, e
                ring.append(point(q, axis))
            face(ring if s > 0 else ring[::-1], c)
        # The bevels that run along this axis.
        for a, e in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
            lo, hi = [0, 0, 0], [0, 0, 0]
            lo[axis], hi[axis] = -1, 1
            lo[u] = hi[u] = a
            lo[v] = hi[v] = e
            quad = [point(lo, u), point(hi, u), point(hi, v), point(lo, v)]
            face(quad if a * e < 0 else quad[::-1], edge)
    for i in (-1, 1):
        for j in (-1, 1):
            for k in (-1, 1):
                tri = [point((i, j, k), a) for a in range(3)]
                face(tri if i * j * k > 0 else tri[::-1], edge)
    FAM = keep


def ball(detail):
    mesh = bmesh.new()
    bmesh.ops.create_icosphere(mesh, subdivisions=detail, radius=1)
    mesh.verts.ensure_lookup_table()
    result = [tuple(v.co) for v in mesh.verts], [tuple(v.index for v in f.verts) for f in mesh.faces]
    mesh.free()
    return result


BALLS = {n: ball(n) for n in (1, 2)}


def lobe(x, y, z, rx, ry, rz, paint, detail=1, rough=0.12, floor=-1.0, alpha=None):
    """A faceted, hand-pinched ball. paint(up, height) colours each corner; floor flattens its base."""
    points, tris = BALLS[detail]
    spin = r(0, 2 * pi)
    c, s = cos(spin), sin(spin)
    made = []
    for px, py, pz in points:
        k = r(1 - rough, 1 + rough)
        qx, qy, qz = (px * c - py * s) * k, (px * s + py * c) * k, max(floor, pz * k)
        made.append(((x + qx * rx, y + qy * ry, z + qz * rz), paint(qz)))
    for t in tris:
        face([made[i][0] for i in t], [made[i][1] for i in t], alpha)


def boulder(x, y, z, w, d, h, color, emit=True, points=15):
    """The hull of scattered points: broad planes and crisp ridges, like split stone."""
    cloud = []
    for i in range(points):
        a, b = 2.4 * i + r(-0.5, 0.5), r(-0.35, 1)
        side = max(0.25, 1 - max(0, b) ** 2.2 * 0.62) * r(0.82, 1.08)
        cloud.append((w * side * cos(a), d * side * sin(a), h * b))
    if not emit:
        return
    mesh = bmesh.new()
    for q in cloud:
        mesh.verts.new(q)
    hull = bmesh.ops.convex_hull(mesh, input=mesh.verts)
    bmesh.ops.recalc_face_normals(mesh, faces=mesh.faces)
    global FAM
    keep, FAM = FAM, STONE
    base = tint(color, r(-0.08, 0.08))
    for f in mesh.faces:
        up = f.normal.z
        shade = mix(tint(base, -0.2), mix(base, "c9bfa6", 0.45), 0.35 + up * 0.75)
        shade = tint(shade, r(-0.05, 0.05))
        face([(x + v.co.x, y + v.co.y, z + v.co.z) for v in f.verts], shade)
    mesh.free()
    FAM = keep


def course_stone(x, y, w, a0, a1, z0, z1, color):
    """One curved, planed stone in a round wall."""
    at = lambda a, radius, z: (x + radius * cos(a), y + radius * sin(a), z)
    b, turn = 0.045, 0.045 / w
    back = [at(a0, w - b, z0), at(a1, w - b, z0), at(a1, w - b, z1), at(a0, w - b, z1)]
    front = [at(a0 + turn, w, z0 + b), at(a1 - turn, w, z0 + b), at(a1 - turn, w, z1 - b), at(a0 + turn, w, z1 - b)]
    face(front, color)
    for i in range(4):
        face([back[i], back[(i + 1) % 4], front[(i + 1) % 4], front[i]], tint(color, 0.12 if i == 2 else -0.04))
    face([back[3], back[2], at(a1, w - 0.4, z1), at(a0, w - 0.4, z1)], tint(color, 0.08))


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


path = land.path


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
# --- The valley floor -------------------------------------------------------------------------
# One triangulated surface. Points crowd along the trail and the waterline, where colour and shape
# change within centimetres, and spread out toward the ridges.
GREENS = ["5f8f35", "7ea43c", "8fae44", "4f7f36"]


def field(x, y, scale, seed=0.0):
    return noise.noise(Vector((x * scale + seed, y * scale - seed, seed * 0.37)))


def ground_paint(x, y, z):
    """Paint, surface family and drainage where the ground passes (x, y)."""
    wide, close = field(x, y, 0.055, 3.1), field(x, y, 0.23, 8.4)
    grass = mix(GREENS[0], GREENS[1], 0.5 + wide * 1.1)
    grass = mix(grass, GREENS[2], close * 1.1)
    grass = mix(grass, GREENS[3], (-wide - 0.12) * 1.6)
    grass = mix(grass, "b2a84e", (field(x, y, 0.09, 21) - 0.24) * 1.5)
    half = abs(x + 4)
    if z < -0.03 and half < 6:
        bed = mix("c7ab78", "a08d6b", 0.5 + close)
        soil = mix("8a6a42", "a5854f", 0.5 + close)
        shore = mix(soil, grass, (z + 0.12) / 0.1)
        return mix(bed, shore, (z + 0.42) / 0.26), 12 if z < -0.36 else 2, 0.1
    away = land.trail_distance(x, y)
    if away > 4.4:
        return grass, 1, 0.5
    reach = 1.86 + 0.5 * field(x, y, 0.3, 14) + 0.34 * field(x, y, 0.95, 5)
    worn = 1 - land.smooth(reach - 0.32, reach + 0.75, away)
    soil = mix("d2a062", "e6bd80", 0.5 + field(x, y, 0.4, 31) * 1.2)
    rut = land.smooth(0.3, 0.62, away) * (1 - land.smooth(0.85, 1.25, away))
    soil = mix(soil, "b98549", rut * 0.6)
    soil = mix(soil, "a58a4b", land.smooth(1.2, 2.3, away) * 0.8)
    return mix(grass, soil, worn), 1 + worn, 0.5 + 0.35 * (1 - rut) * worn - 0.3 * rut * worn


def ground_points():
    left, right, low, high = land.EDGE
    points = []

    def scatter(step, keep):
        nx, ny = int((right - left) / step), int((high - low) / step)
        for i in range(nx + 1):
            for j in range(ny + 1):
                x = left + (right - left) * i / nx + (r(-0.36, 0.36) * step if 0 < i < nx else 0)
                y = low + (high - low) * (j + (i % 2) * 0.5 * (0 < j < ny)) / ny + (r(-0.36, 0.36) * step if 0 < j < ny else 0)
                if keep(x, y):
                    points.append((x, y))

    trail = lambda x, y: land.trail_distance(x, y)
    # The waterline and the foot of each bank follow their own rows of points.
    y = low
    while y <= high:
        for side in (-1, 1):
            out = land.bank_out(y, side)
            for f in (2.94, 2.94 + (0.06 + out) * 0.35, 2.94 + (0.06 + out) * 0.7, 3.02 + out, 3.6 + out):
                points.append((-4 + side * f, y))
        points.extend([(-4 + 1.4 * sin(y * 1.7), y), (-4 - 1.4 * sin(y * 2.3), y)])
        y += 0.62
    bank = lambda x: 2.7 < abs(x + 4) < 5.4
    scatter(0.44, lambda x, y: trail(x, y) < 3.1 and not (abs(x + 4) < 5.4 and abs(y - crossing.FORD_Y) > 4.4))
    scatter(1.15, lambda x, y: 3.1 <= trail(x, y) < 8 and not bank(x) and abs(x + 4) > 2.9)
    scatter(2.3, lambda x, y: trail(x, y) >= 8 and abs(x + 4) > 5.4)
    # Sample both banks past the riding area so distant triangles cannot cut across the water.
    for rows, section in ((range(land.OUTLET_END - 1, int(low)), land.outlet_section),
                          (range(int(high) + 1, land.POOL_END + 2), land.pool_section)):
        for y in rows:
            center, width, _ = section(y)
            points.append((center, y))
            for side in (-1, 1):
                for offset in (width * 0.68, width, width + 0.85, width + 2.4):
                    points.append((center + side * offset, y))
    # Beyond the riding area, rings widen with distance.
    radius = 1.0
    while radius < 400:
        step = 3.6 + radius * 0.034
        around = 2 * (right - left + high - low) + 2 * pi * radius
        count = int(around / step)
        for i in range(count):
            t = (i + r(-0.3, 0.3)) / count * around
            x, y = offset_box(t % around, radius + r(-0.3, 0.3) * step)
            points.append((x, y))
        radius += step
    return points


def offset_box(t, d):
    """Walk around the riding area at distance d, rounding its corners."""
    left, right, low, high = land.EDGE
    arc = pi * d / 2
    for (ax, ay), (bx, by), turn in [((left, low), (right, low), -pi / 2), ((right, low), (right, high), 0),
                                     ((right, high), (left, high), pi / 2), ((left, high), (left, low), pi)]:
        length = hypot(bx - ax, by - ay)
        if t < length:
            return ax + (bx - ax) * t / length + d * cos(turn), ay + (by - ay) * t / length + d * sin(turn)
        t -= length
        if t < arc:
            a = turn + t / arc * pi / 2
            return bx + d * cos(a), by + d * sin(a)
        t -= arc
    return left - d, low


def hum(x, y):
    return noise.noise(Vector((x, y, 0.5))) + 0.45 * noise.noise(Vector((x * 2.1 + 9, y * 2.1, 4.5)))


def wild_paint(x, y, z, steep):
    forest = mix("55803a", "3f6b38", 0.5 + field(x, y, 0.03, 2.2) * 1.4)
    forest = mix(forest, "93a04a", field(x, y, 0.045, 12) * 0.9)
    rock = mix("666f82", "8d7766", 0.5 + field(x, y, 0.02, 6))
    left, right, low, high = land.EDGE
    out = hypot(max(left - x, 0, x - right), max(low - y, 0, y - high))
    bare = land.smooth(17, 34, z + field(x, y, 0.05, 9) * 14) + land.smooth(0.62, 0.95, steep) * land.smooth(6, 14, z)
    bare += land.smooth(120, 210, out)  # Woods thin to blue stone before the far ridges.
    return forest, rock, min(1, bare)


def paint_corner(p, c, fam, drain, n, contact=0.0):
    colors.append((*[(v / 255) ** 1.42 for v in c], 0, p[0], p[1], (fam + 0.25) / 16, shelter_at(p, n), drain, contact))


def build_ground():
    """Return (inside, outside) triangles over shared points."""
    state = random.getstate()
    random.seed(20)
    flat = ground_points()
    spots, _, tris, *_ = delaunay_2d_cdt([Vector(q) for q in flat], [], [], 0, 0.02)
    random.setstate(state)
    solid = []
    for q in spots:
        z = land.beyond(q.x, q.y, hum)
        near = land.trail_distance(q.x, q.y) if abs(q.x) < 80 and abs(q.y) < 70 else 99
        # A few centimetres of tilt give the meadow facets. The ridden trail stays true.
        if near > 3.2 and abs(q.x + 4) > 5.4 and z >= 0:
            z += (random.Random(int(q.x * 91 + q.y * 7919)).random() - 0.5) * min(0.16, (near - 3.2) * 0.05)
        solid.append((q.x, q.y, z))
    left, right, low, high = land.EDGE
    inside, outside = [], []
    for t in tris:
        x, y = sum(solid[i][0] for i in t) / 3, sum(solid[i][1] for i in t) / 3
        (inside if left - 4 < x < right + 4 and low - 4 < y < high + 4 else outside).append(t)
    return solid, inside, outside


solid, inside, outside = build_ground()
painted = {}
for t in inside:
    a, b, c = [solid[i] for i in t]
    normal = (Vector(b) - Vector(a)).cross(Vector(c) - Vector(a)).normalized()
    n = len(verts)
    verts.extend((a, b, c))
    faces.append((n, n + 1, n + 2))
    for i in t:
        if i not in painted:
            painted[i] = ground_paint(*solid[i])
        paint_corner(solid[i], *painted[i], normal)
crossing.draw_setts(face)
crossing.draw_high_span(face, block)
# Pebbles collect along the foot of each bank and thin out mid-stream.
random.seed(17)
for i in range(520):
    y = r(-64, 64)
    side = pick([-1, 1])
    x = -4 + side * (3 - abs(random.gauss(0, 1.1)))
    if abs(x + 4) < 3:
        taper(x, y, -0.52, r(0.05, 0.24), r(0.02, 0.1), r(0.03, 0.11),
              pick(["8d8576", "a39a86", "6f6a62", "c2b08a"]), 5, 0.25)
random.seed(462)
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
    for s in (-1, 1):
        block(-7.0 + i * 0.30, s * 2.36, 0.026, 0.05, 0.05, 0.016, "493331")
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


# --- Buildings --------------------------------------------------------------------------------
def shingles(x, y, z, side, length, slope, rows, palette, tilt):
    """Overlapping hand-split shingles down one side of a roof."""
    down = slope / rows
    for j in range(rows):
        t = (j + 0.5) / rows - 0.5
        cy = y - side * t * slope * cos(tilt) * -1
        cz = z - t * slope * sin(tilt)
        n = int(length / 0.62)
        shift = 0.5 * (j % 2)
        for i in range(n + (j % 2)):
            a = max(-length / 2, -length / 2 + (i - shift) * length / n)
            b = min(length / 2, -length / 2 + (i + 1 - shift) * length / n)
            if b - a < 0.08:
                continue
            block(x + (a + b) / 2, cy, cz + r(0, 0.022), b - a - 0.02, down * 1.22, 0.075,
                  tint(pick(palette), r(-0.1, 0.1)), -side * (tilt - 0.05), 0.012)


ROOFS = [["b8432a", "c4502e", "a63a27"], ["b8432a", "c65a30", "a63a27"], ["47696d", "527a7a", "3c5b63"]]


def window(x, y, z, s):
    block(x, y, z, 0.2, 1.36, 1.5, wood)
    for k in (-1, 1):
        for m in (-1, 1):
            block(x + s * 0.09, y + k * 0.285, z + m * 0.31, 0.08, 0.47, 0.53, "ffb633", 0, 0)
    block(x + s * 0.09, y, z - 0.83, 0.34, 1.6, 0.1, "985b38")
    for k in (-1, 1):  # Painted shutters, folded back.
        block(x + s * 0.09, y + k * 0.86, z, 0.07, 0.3, 1.42, "4f8580")
        for m in (-0.4, 0, 0.4):
            block(x + s * 0.135, y + k * 0.86, z + m, 0.03, 0.24, 0.07, "3f6f6c", 0, 0)
    # A flower box: two shades of leaf and a spill of blooms.
    block(x + s * 0.28, y, z - 0.68, 0.24, 1.2, 0.2, "8d5230")
    global FAM
    for i in range(9):
        FAM = FOLIAGE
        lobe(x + s * 0.29, y - 0.52 + i * 0.13, z - 0.53, 0.1, 0.1, r(0.09, 0.15),
             lambda up: mix("3f6d2e", "7da044", up * 0.5 + 0.5), 1, 0.2)
        FAM = DECO
        taper(x + s * r(0.27, 0.38), y - 0.52 + i * 0.13, z - 0.45 + r(-0.03, 0.05), 0.03, 0.06, 0.06,
              pick(["f05a43", "ffd05a", "f7efe0"]), 5)
        FAM = None


def cabin(x, y, roof):
    global FAM
    block(x, y, 1.6, 6, 6, 3.2, "f3dfb4", 0, 0.02)
    # A footing of split stones, each its own size.
    for s in (-1, 1):
        for axis in (0, 1):
            t = -3.1
            while t < 3.05:
                w = min(r(0.42, 0.85), 3.12 - t)
                h = r(0.44, 0.68)
                stone = tint(pick(["8f8577", "a0937f", "7f7a72"]), r(-0.08, 0.08))
                FAM = STONE
                if axis == 0:
                    block(x + s * 3.05, y + t + w / 2, h / 2 - 0.05, 0.24, w - 0.03, h + 0.1, stone, 0, 0.045)
                else:
                    block(x + t + w / 2, y + s * 3.05, h / 2 - 0.05, w - 0.03, 0.24, h + 0.1, stone, 0, 0.045)
                FAM = None
                t += w
    for s in (-1, 1):
        # Boarded gable under a deep eave.
        for i in range(13):
            b = -2.76 + i * 0.46
            top = 5.45 - abs(b) * 0.75
            block(x + s * 3.0, y + b, (3.2 + top) / 2, 0.12, 0.44, max(0.1, top - 3.2),
                  tint("c08347", r(-0.12, 0.1)), 0, 0.02)
        block(x, y + s * 1.75, 4.13, 7, 4.48, 0.16, "743928", -s * 0.644, 0)
        shingles(x, y + s * 1.75, 4.27, s, 7.1, 4.5, 9, roof, 0.644)
        for j in (-2.85, -0.85, 0.85, 2.85):
            block(x + s * 3, y + j, 1.63, 0.24, 0.2, 3.26, wood)
        for j in (-1, 1):  # Barge boards and knee braces.
            block(x + s * 3.52, y + j * 1.77, 4.17, 0.1, 4.55, 0.26, "985b38", -j * 0.644)
            block(x + s * 3.02, y + j * 2.36, 0.93, 0.13, 1.0, 0.13, wood, j * 0.7)
        # The door, its frame and a worn step.
        for i in range(5):
            block(x + s * 3.03, y - 0.52 + i * 0.26, 1.13, 0.12, 0.25, 2.2, tint("8a5230", r(-0.12, 0.12)))
        block(x + s * 3.05, y, 2.31, 0.2, 1.7, 0.18, "985b38")
        for z in (0.55, 1.75):
            block(x + s * 3.1, y, z, 0.05, 1.2, 0.09, "453037", 0, 0)
        block(x + s * 3.13, y + 0.42, 1.1, 0.08, 0.07, 0.17, "dfa342", 0, 0)
        FAM = STONE
        block(x + s * 3.38, y, 0.07, 0.6, 1.7, 0.2, "a39a86", 0, 0.05)
        FAM = None
        for j in (-1.85, 1.85):
            window(x + s * 3.02, y + j, 1.75, s)
        block(x + s * 3, y, 3.14, 0.22, 6.14, 0.22, wood)
        block(x, y + s * 3.02, 3.0, 6.1, 0.14, 0.2, wood)
        for j in (-2.9, -1, 1, 2.9):
            block(x + j, y + s * 3.02, 1.6, 0.19, 0.12, 3.0, wood)
        for i in range(9):  # Rafter ends in the shade of the eave.
            block(x - 3.2 + i * 0.8, y + s * 3.36, 2.93, 0.12, 0.5, 0.13, wood, -s * 0.644, 0)
    for i in range(12):
        block(x - 3.25 + i * 0.59, y, 5.6, 0.62, 0.4, 0.13, tint(roof[2], r(-0.12, 0.08)))
    # A chimney laid in courses.
    for j in range(8):
        for i, k in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
            FAM = STONE
            block(x + 1.5 + i * 0.19, y + 1 + k * 0.19, 3.86 + j * 0.31, 0.37 + r(0, 0.05), 0.37 + r(0, 0.05), 0.3,
                  tint(pick(["92705f", "a08070", "846258"]), r(-0.1, 0.1)), 0, 0.03)
            FAM = None
    block(x + 1.5, y + 1, 6.36, 0.98, 0.98, 0.14, "877268")
    block(x + 1.5, y + 1, 6.47, 0.6, 0.6, 0.1, "453037")


def log(x, y, z, length, radius, along_x=True, color="7a4a2e"):
    """A sawn log with pale end grain."""
    ring = [(cos(i * pi / 4) * radius, sin(i * pi / 4) * radius) for i in range(8)]
    ends = []
    for s in (-1, 1):
        ends.append([(x + s * length / 2, y + a, z + b) if along_x else (x + a, y + s * length / 2, z + b) for a, b in ring])
    global FAM
    keep, FAM = FAM, BARK
    for i in range(8):
        q = [ends[0][i - 1], ends[1][i - 1], ends[1][i], ends[0][i]]
        face(q[::-1] if along_x else q, tint(color, r(-0.1, 0.1)))
    FAM = WOOD
    face(ends[0][::-1] if along_x else ends[0], "dcb482")
    face(ends[1] if along_x else ends[1][::-1], "dcb482")
    FAM = keep


def woodpile(x, y, count, along_x=True):
    for row in range(4):
        for i in range(count - row):
            t = (i - (count - row - 1) / 2) * 0.27
            log(x + (0 if along_x else t), y + (t if along_x else 0), 0.13 + row * 0.235, r(0.85, 1.0), 0.13, along_x,
                pick(["7a4a2e", "6a4029", "87573a"]))


def barrel(x, y, z=0):
    taper(x, y, z, 0.27, 0.34, 0.42, "985b38", 10, 0.01)
    taper(x, y, z + 0.42, 0.34, 0.27, 0.42, "9e612b", 10, 0.01)
    for h, w in ((0.1, 0.31), (0.68, 0.315)):
        taper(x, y, z + h, w, w, 0.06, "453037", 10, 0)


def crate(x, y, z, apples=True):
    for s in (-1, 1):
        for h in (0.1, 0.27):
            block(x, y + s * 0.27, z + h, 0.7, 0.04, 0.14, "c18a50", 0, 0.01)
            block(x + s * 0.34, y, z + h, 0.04, 0.54, 0.14, "c18a50", 0, 0.01)
    block(x, y, z + 0.04, 0.7, 0.54, 0.05, "8a5a34")
    if apples:
        global FAM
        FAM = DECO
        for i in range(12):
            lobe(x - 0.24 + (i % 4) * 0.16, y - 0.16 + (i // 4) * 0.16, z + 0.33 + r(-0.02, 0.04), 0.085, 0.085, 0.08,
                 lambda up, c=pick(["d8432c", "e0662f", "c6d04a"]): mix(tint(c, -0.35), c, up * 0.6 + 0.6), 1, 0.05)
        FAM = None


def bale(x, y, z, turn=0):
    global FAM
    FAM = CLOTH
    block(x, y, z + 0.26, 1.05 if not turn else 0.6, 0.6 if not turn else 1.05, 0.52, tint("dfb455", r(-0.08, 0.08)), 0, 0.06)
    for k in (-0.25, 0.25):
        block(x + (0 if turn else k), y + (k if turn else 0), z + 0.265, 0.62 if turn else 0.04, 0.04 if turn else 0.62, 0.54, "8a5a34", 0, 0)
    FAM = None


for (cx, cy), roof in zip(CABINS, ROOFS):
    cabin(cx, cy, roof)
# Signs of life. Every prop leans on a wall that faces away from the ridden line.
woodpile(17.2, -8.75, 7, False)
block(17.2, -8.78, 1.25, 2.3, 1.05, 0.08, "985b38", 0.16)
barrel(19.6, -8.5)
crate(15.1, -8.6, 0)
woodpile(33.7, 14.8, 6)
barrel(26.5, 15.4)
barrel(26.35, 14.65)
crate(26.45, 11.1, 0)
crate(26.5, 11.15, 0.36)
bale(26.2, 16.5, 0, 1)
woodpile(-36.8, 9.75, 7, False)
bale(-32.4, 8.4, 0)
bale(-32.3, 7.7, 0)
bale(-32.35, 8.05, 0.52)
barrel(-32.6, 3.4)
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
# --- Forest layout ----------------------------------------------------------------------------
# Trees stand in groves with glades between them, closer together toward the forest edge. A few old
# firs frame the entrance and golden broadleaves mark the bridge and the bend.
trees = [(-17, 5.6, 13.5, "pine"), (-15.2, -6.1, 12.5, "pine"), (-11, 6.6, 8.2, "gold"), (-7.8, -6.5, 8.6, "gold"),
         (-19.2, 7.7, 10, "pine"), (-20.5, 5.9, 7, "pine"), (-17.8, -7.9, 9, "pine"), (4.6, 9.6, 7.6, "birch"),
         (6.0, 10.8, 8.6, "birch"), (3.3, 11.4, 6.8, "birch"), (25.6, -4.6, 8.4, "gold"), (36.5, 6.6, 9.2, "gold")]
state = random.getstate()
random.seed(77)
for i in range(16000):
    if len(trees) >= 430:
        break
    x, y = r(-69, 61), r(-63, 63)
    edge = min(x + 71, 63 - x, y + 65, 65 - y)
    grove = field(x, y, 0.05, 41) + 0.3 * field(x, y, 0.13, 4) + 0.34 * (1 - land.smooth(2, 22, edge))
    if grove < 0.06 + r(-0.1, 0.12):
        continue
    if land.trail_distance(x, y) < r(5.6, 7.4) or abs(x + 4) < r(6.4, 7.4) or any(
            hypot(x - a, y - b) < rad + 0.8 for a, b, rad in land.PADS):
        continue
    kind = "gold" if field(x, y, 0.035, 63) > 0.3 and r(0, 1) < 0.55 else "birch" if (
        abs(x + 4) < 15 and r(0, 1) < 0.35) else "pine"
    h = r(5, 9) + 4.5 * land.smooth(0.05, 0.6, grove) + (r(-3, 0) if r(0, 1) < 0.3 else 0)
    if kind != "pine":
        h = min(h, 9.5) * 0.92
    gap = 1.5 + h * 0.13
    if any(abs(x - a) < 6 and hypot(x - a, y - b) < gap + k * 0.1 for a, b, k, _ in trees):
        continue
    trees.append((x, y, h, kind))
random.setstate(state)


def limb(a, b, ra, rb, color, n=6):
    a, b = Vector(a), Vector(b)
    axis = (b - a).normalized()
    u = axis.cross(Vector((0.3, 1, 0.1))).normalized()
    v = axis.cross(u)
    rings = [[tuple(p + (u * cos(2 * pi * i / n) + v * sin(2 * pi * i / n)) * w) for i in range(n)]
             for p, w in ((a, ra), (b, rb))]
    for i in range(n):
        face([rings[0][i - 1], rings[0][i], rings[1][i], rings[1][i - 1]], color)


trunks = []
for x, y, h, kind in trees:
    z = land.height(x, y)
    BASE = z
    FAM = BARK
    lean = r(-0.02, 0.02) * h
    if kind == "birch":
        limb((x, y, z - 0.2), (x + lean, y, z + h * 0.74), h * 0.021, h * 0.009, "ebe5d6", 7)
        for i in range(7):
            t = r(0.05, 0.6)
            taper(x + lean * t, y, z + h * 0.74 * t, h * 0.0225 * (1 - t * 0.5), h * 0.0225 * (1 - t * 0.5), r(0.04, 0.12), "4a4038", 7, 0.02)
    else:
        bark = mix("5d3626", "7b4c33", r(0, 1))
        girth = h * (0.031 if kind == "pine" else 0.036)
        for i in range(5):  # Roots grip the ground.
            a = i * 2 * pi / 5 + r(-0.3, 0.3)
            limb((x + cos(a) * girth * 2.4, y + sin(a) * girth * 2.4, z - 0.12), (x + cos(a) * girth * 0.4, y + sin(a) * girth * 0.4, z + girth * 2.4),
                 girth * 0.34, girth * 0.5, tint(bark, -0.08), 5)
        limb((x, y, z - 0.2), (x + lean, y, z + h * (0.8 if kind == "pine" else 0.46)), girth, girth * 0.42, bark, 8)
        if kind == "gold":
            for i in range(4):
                a = i * 1.9 + x
                limb((x + lean * 0.8, y, z + h * 0.33), (x + cos(a) * h * 0.17, y + sin(a) * h * 0.17, z + h * 0.6), girth * 0.5, girth * 0.2, bark, 5)
    FAM = None
    trunks.append((x, y, z, h, kind))
BASE = 0
# Fallen timber and stumps in the glades.
for x, y, length, along in [(-24, 11.5, 3.4, True), (-9.5, -21.5, 2.6, False), (13.5, -14.5, 3.0, True), (41, -6, 3.2, False)]:
    log(x, y, land.height(x, y) + 0.2, length, 0.27, along)
    taper(x + 1.2, y + 1.6, land.height(x + 1.2, y + 1.6) - 0.1, 0.42, 0.33, 0.55, wood, 9, 0.08)
    taper(x + 1.2, y + 1.6, land.height(x + 1.2, y + 1.6) + 0.45, 0.31, 0.29, 0.03, "dcb482", 9, 0.05)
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
trail_sign(27.4, 0.7, "BEWARE OF HORSE", 2.75, "f05a43")
random.setstate(state)
# A mill above the hairpin gives the rider a bearing from either bank.
state = random.getstate()
taper(22, 0.6, 0, 2.5, 1.54, 8.6, "f3dfb4", 12, 0.02)
for z, w in [(5.6, 2.12), (8.5, 1.89)]:
    taper(22, 0.6, z, w, w, 0.26, wood, 12, 0)
FAM = STONE
for j in range(5):  # Fitted footing courses, stepping in as they rise, with a gap for the door.
    w, foot, count = 2.82 - j * 0.075, j * 0.33 - 0.06, 17
    for i in range(count):
        a0, a1 = [(i + k + 0.5 * (j % 2)) * 2 * pi / count for k in (0.03, 0.97)]
        if any(abs(a % (2 * pi) - pi) < 0.33 for a in (a0, a1)) or (j == 4 and i % 3 == 1):
            continue
        course_stone(22, 0.6, w * r(0.985, 1.025), a0, a1, foot, foot + 0.31, tint(pick(["9a8f80", "877e74", "aa9c85"]), r(-0.09, 0.09)))
FAM = ROOF
for j in range(5):  # The cap sheds rain over overlapping rings.
    w = 2.2 - j * 0.41
    taper(22, 0.6, 8.7 + j * 0.46, w, w * 0.72, 0.52, ["a63a27", "b8432a", "c4502e", "b8432a", "a63a27"][j], 12, 0.02)
FAM = None
taper(22, 0.6, 10.95, 0.1, 0.03, 0.7, "dfa342", 6, 0)
for a, z in [(pi, 4.1), (pi * 0.62, 2.6), (pi * 1.38, 6.6), (0.3, 4.4)]:  # Small lit windows up the stair.
    w = 2.5 - z * 0.112
    q = (22 + w * cos(a), 0.6 + w * sin(a))
    if abs(cos(a)) > 0.8:
        block(q[0], q[1], z, 0.22, 0.72, 0.92, wood)
        block(q[0] + (0.08 if cos(a) > 0 else -0.08), q[1], z, 0.16, 0.46, 0.66, "ffb633", 0, 0)
block(19.62, 0.6, 1.2, 0.5, 1.7, 2.5, wood)
for i in range(5):
    block(19.4, 0.6 - 0.5 + i * 0.25, 1.15, 0.16, 0.24, 2.24, tint("8a5230", r(-0.12, 0.12)))
block(19.3, 1.0, 1.1, 0.08, 0.08, 0.16, "dfa342", 0, 0)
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


# --- Trees ------------------------------------------------------------------------------------
UNDER = "14352f"


def pine(x, y, z, h, palette, boughs=8):
    """Tiers of drooping boughs. Each is folded along its spine, dark inside and pale at the tip."""
    tiers = 5 if h < 6 else 6 if h < 9 else 8
    spin = r(0, pi)
    for j in range(tiers):
        t = j / (tiers - 1)
        zc = z + h * (0.2 + 0.68 * t)
        reach = h * (0.225 * (1 - t) ** 0.85 + 0.03)
        count = max(5, boughs - int(3 * t))
        base = mix(palette[0], palette[1], t + r(-0.12, 0.12))
        for i in range(count):
            a = spin + 2 * pi * i / count + r(-0.13, 0.13)
            long = reach * r(0.82, 1.14)
            wide = pi / count * 1.2
            sag = r(0.7, 1.35)
            at = lambda angle, radius, rise: (x + cos(angle) * radius, y + sin(angle) * radius, zc + h * rise)
            root = at(a, 0.0, 0.1)
            low = at(a, long * 0.12, 0.005)
            mid = at(a, long * 0.56, 0.03)
            tip = at(a, long, -0.05 * sag)
            left, right = at(a + wide, long * 0.66, -0.03 * sag), at(a - wide, long * 0.66, -0.03 * sag)
            dark, body, pale = tint(base, -0.38), base, mix(base, palette[2], 0.75)
            face([root, mid, left], [dark, body, body])
            face([mid, tip, left], [body, pale, body])
            face([root, right, mid], [dark, tint(body, -0.08), body])
            face([mid, right, tip], [body, tint(body, -0.08), pale])
            face([low, left, tip], UNDER)
            face([low, tip, right], UNDER)
        spin += 0.47
    taper(x, y, z + h * 0.9, h * 0.038, 0.0, h * 0.13, mix(palette[1], palette[2], 0.6), 6, 0.05)


def leaves(x, y, z, w, count, size, paint):
    """Leaves stand off each mass, so its outline reads as foliage and its planes catch separate lights."""
    for i in range(count):
        a, b = r(0, 2 * pi), r(-0.55, 1.35)
        away = Vector((cos(a) * cos(b), sin(a) * cos(b), sin(b)))
        q = Vector((x, y, z)) + away * w * r(0.9, 1.02)
        u = away.cross(Vector((r(-1, 1), r(-1, 1), 1))).normalized()
        v = (away * r(0.5, 1.1) + u.cross(away) * r(-0.9, 0.9)).normalized()
        k = size * r(0.75, 1.5)
        low = paint(sin(b) * 0.8)
        quad = [q - v * k * 0.4, q + u * k * 0.62 + v * k * 0.5, q + v * k * 1.5, q - u * k * 0.62 + v * k * 0.5]
        face([tuple(p) for p in quad], [tint(low, -0.12), low, tint(low, 0.16), low])
        face([tuple(p) for p in quad[::-1]], tint(low, -0.1))


def leafy(x, y, z, h, palette, lobes, spread, start):
    """Rounded, overlapping masses of leaves with sunlit crowns, plus loose leaves on the outline."""
    paint = lambda up: mix(palette[0], palette[1], up + 0.75) if up < 0.25 else mix(palette[1], palette[2], up * 1.2 - 0.3)
    masses = [(0, 0, h * (start + 0.36), h * spread * 1.15)]
    for j in range(lobes):
        a = j * 2.4 + x
        t = j / lobes
        away = h * spread * (1.12 - 0.62 * t) * r(0.85, 1.15)
        masses.append((away * cos(a), away * sin(a), h * (start + 0.06 + 0.42 * t), h * spread * r(0.62, 0.9) * (1 - 0.25 * t)))
    for dx, dy, dz, w in masses:
        lobe(x + dx, y + dy, z + dz, w * 0.95, w * 0.95, w * r(0.74, 0.9), paint, 2, 0.1, -0.68)
        leaves(x + dx, y + dy, z + dz, w, int(34 + 34 * w), h * 0.024, paint)


PINES = [["1d5344", "2f7a58", "8fbf62"], ["275a35", "478040", "a9bd52"], ["1b4a4b", "2c7068", "7fc08c"]]
GOLDS = [["9c4a18", "e08a22", "ffcb4d"], ["8d3a17", "d3691f", "f7a637"], ["94591a", "e3a62c", "ffe07a"]]
AO = False
for x, y, z, h, kind in trunks:
    if kind == "pine":
        stand = field(x, y, 0.045, 17)
        pine(x, y, z, h, PINES[0 if abs(stand) < 0.14 else 1 if stand > 0 else 2])
    elif kind == "gold":
        leafy(x, y, z, h, pick(GOLDS), 11, 0.155, 0.36)
    else:
        leafy(x, y, z, h, ["7f8a2a", "c9b93c", "f7e06e"], 9, 0.088, 0.4)
AO = True
export("Foliage")

# --- Stone ------------------------------------------------------------------------------------
STONES = ["8d897f", "9a9184", "7f8280"]


def stones(x, y, z, size, count, clearance=2.9):
    """One large stone and the smaller ones that broke from it."""
    for i in range(count):
        w = size * (1 if i == 0 else r(0.22, 0.55))
        a = r(0, 2 * pi)
        dx, dy = (0, 0) if i == 0 else (cos(a) * size * r(0.9, 1.6), sin(a) * size * r(0.9, 1.6))
        ok = not crossing.near_route(x + dx, y + dy, clearance + w) and land.trail_distance(x + dx, y + dy) > clearance + w
        foot = land.floor(x + dx, y + dy) if z is None else z
        global BASE
        BASE = foot
        boulder(x + dx, y + dy, foot - w * 0.15, w * r(0.85, 1.2), w * r(0.75, 1.05), w * r(0.7, 1.05), pick(STONES), ok)
        BASE = 0


# Groups along the banks leave open water and open grass between them.
random.seed(905)
for side in (-1, 1):
    y = -62
    while y < 62:
        y += r(1.6, 6.8)
        if abs(y) < 4 or abs(y - crossing.HIGH_Y) < 3.4:
            continue
        reach = land.bank_out(y, side)
        stones(-4 + side * (3.0 + reach * r(0.2, 0.9)), y, None, r(0.3, 0.95), int(r(2, 6)), 2.6)
for i in range(9):  # Midstream stones split the current well away from every crossing.
    y = pick([r(-58, -34), r(-22, -18), r(8, 60)])
    stones(-4 + r(-1.6, 1.6), y, -0.6, r(0.4, 0.7), 3, 4)
for i in range(70):
    x, y = r(-66, 58), r(-60, 60)
    if abs(x + 4) > 7 and land.trail_distance(x, y) > 4.2 and all(hypot(x - a, y - b) > c + 1 for a, b, c in land.PADS):
        stones(x, y, None, r(0.35, 1.3), int(r(1, 5)), 3.4)
# Broad ledges above the stream, stacked in worn steps.
random.seed(881)
for x, y, width, height in [(-9.2, -18.2, 1.7, 1.1), (-10.4, -19.4, 1.8, 1.7), (-8.4, -20.6, 1.3, 0.8),
                           (2.2, -17.2, 1.7, 1.3), (3.2, -19.4, 2.0, 1.9), (1.4, -21.4, 1.2, 0.9),
                           (-9.9, -31.6, 2.05, 1.8), (-12.6, -31.7, 1.35, 1.6),
                           (3.0, -32.1, 2.1, 1.75), (5.3, -31.2, 1.5, 1.1)]:
    z = land.floor(x, y)
    for j in range(3):
        w = width * (1 - j * 0.2)
        boulder(x + r(-0.12, 0.12), y + r(-0.12, 0.12), z - 0.2 + height * j / 3, w, w * 0.9, height * 0.42, pick(STONES),
                not crossing.near_route(x, y, 2 + w * 0.7), 18)
export("Grove")


def fir(x, y, z, h, palette):
    """A lighter pine for the edge of the forest: folded boughs without the fine ones."""
    FAM_BARK = mix("5d3626", "7b4c33", r(0, 1))
    global FAM
    FAM = BARK
    limb((x, y, z - 0.3), (x, y, z + h * 0.5), h * 0.03, h * 0.017, FAM_BARK, 5)
    FAM = None
    spin = r(0, pi)
    for j in range(5):
        t = j / 4
        zc, reach = z + h * (0.2 + 0.62 * t), h * (0.22 * (1 - t) ** 0.85 + 0.045)
        base = mix(palette[0], palette[1], t + r(-0.1, 0.15))
        for i in range(6):
            a, long, wide = spin + i * pi / 3 + r(-0.12, 0.12), reach * r(0.84, 1.14), pi / 6 * 1.2
            at = lambda angle, radius, rise: (x + cos(angle) * radius, y + sin(angle) * radius, zc + h * rise)
            root, tip, low = at(a, 0, 0.14), at(a, long, -0.05), at(a, long * 0.12, 0.005)
            left, right = at(a + wide, long * 0.66, -0.03), at(a - wide, long * 0.66, -0.03)
            dark, pale = tint(base, -0.34), mix(base, palette[2], 0.7)
            face([root, tip, left], [dark, pale, base])
            face([root, right, tip], [dark, tint(base, -0.08), pale])
            face([low, left, tip], UNDER)
            face([low, tip, right], UNDER)
        spin += 0.5


def build_verge():
    """Small things nobody collides with: the boundary fence, turf behind it, pebbles and fallen leaves."""
    global FAM
    state = random.getstate()
    random.seed(311)
    left, right, low, high = land.EDGE
    # A rustic fence marks the edge of the riding area, with a gate wherever the trail leaves it.
    corners = [(left - 0.4, low - 0.4), (right + 0.4, low - 0.4), (right + 0.4, high + 0.4), (left - 0.4, high + 0.4)]
    for (ax, ay), (bx, by) in zip(corners, corners[1:] + corners[:1]):
        count = round(hypot(bx - ax, by - ay) / 2.7)
        posts = []
        for i in range(count + 1):
            x, y = ax + (bx - ax) * i / count, ay + (by - ay) * i / count
            posts.append((x, y, land.beyond(x, y, hum)))
        for i, (x, y, z) in enumerate(posts):
            if abs(x + 4) < 7.5:
                continue
            FAM = WOOD
            limb((x, y, z - 0.4), (x + r(-0.04, 0.04), y + r(-0.04, 0.04), z + r(1.12, 1.3)), 0.1, 0.08, tint(wood, r(-0.1, 0.15)), 6)
            if i == len(posts) - 1 or abs(posts[i + 1][0] + 4) < 7.5:
                continue
            u, v, w = posts[i + 1]
            for rise in (0.45, 0.92):
                limb((x, y, z + rise + r(-0.05, 0.05)), (u, v, w + rise + r(-0.05, 0.05)), 0.065, 0.05, tint("985b38", r(-0.12, 0.12)), 5)
    FAM = None
    for x, y in ((left - 0.7, 0), (right + 0.7, path(right))):
        for s in (-1, 1):
            block(x, y + s * 2.2, 1.05, 0.3, 0.3, 2.3, wood)
            taper(x, y + s * 2.2, 2.2, 0.3, 0.05, 0.22, "374455", 4, 0)
        for rise in (0.35, 0.7, 1.05, 1.4):
            block(x, y, rise, 0.07, 4.1, 0.13, tint("ae7141", r(-0.1, 0.1)))
        block(x + 0.05, y, 0.88, 0.05, 4.25, 0.12, "985b38", 0.25)
    from mathutils.bvhtree import BVHTree
    tree = BVHTree.FromPolygons(solid, inside + outside)

    def foot(x, y):
        hit = tree.ray_cast(Vector((x, y, 200)), Vector((0, 0, -1)))
        return hit[0].z if hit[0] else None

    for i in range(3400):  # Turf carries on behind the fence.
        x, y = offset_box(r(0, 540), 0.7 + 13 * r(0, 1) ** 1.5)
        if abs(x + 4) < 7 or land.trail_distance(x, y) < 2.6 or field(x, y, 0.12, 4) < -0.25:
            continue
        z, size = foot(x, y) - 0.02, r(0.9, 1.7)
        for j in range(5):
            a, away = j * 2.4 + i, 0.05 * j
            bx, by, tall, lean = x + away * cos(a), y + away * sin(a), r(0.24, 0.44) * size, r(0.05, 0.2)
            sx, sy = -0.03 * size * sin(a), 0.03 * size * cos(a)
            face([(bx - sx, by - sy, z), (bx + sx, by + sy, z), (bx + lean * cos(a), by + lean * sin(a), z + tall)],
                 ["5b8a35", "5b8a35", pick(["a9c64c", "bed057", "93b945"])])
    for i in range(150):
        x, y = offset_box(r(0, 540), r(1.5, 22))
        if abs(x + 4) < 8 or land.trail_distance(x, y) < 3.5:
            continue
        w = r(0.5, 1.1)
        lobe(x, y, foot(x, y) + w * 0.4, w, w, w * 0.8, lambda up: mix("2c5a31", "86a548", up * 0.6 + 0.4), 1, 0.16, -0.7)
    FAM = STONE
    for i in range(5200):  # Pebbles the hooves have kicked to the edges of the trail.
        x, y = r(-70, 62), r(-34, 22)
        away = land.trail_distance(x, y)
        if not 1.0 < away < 3.0 or r(0, 1) > 1.25 - abs(away - 1.9) or abs(x + 4) < 5.2:
            continue
        w = r(0.02, 0.05) if i % 5 else r(0.05, 0.095)
        taper(x, y, foot(x, y) - w * 0.4, w, w * 0.55, w * 0.95, tint(pick(["a39a86", "8d8576", "b5a78c"]), r(-0.1, 0.1)), 5, 0.25)
    FAM = DECO
    fallen = [(x, y, h) for x, y, z, h, kind in trunks if kind != "pine"]
    for i in range(3600):  # Leaves lie where the golden trees dropped them.
        tx, ty, h = fallen[i % len(fallen)]
        a, away = r(0, 2 * pi), h * 0.62 * r(0, 1) ** 0.7
        x, y = tx + away * cos(a), ty + away * sin(a)
        if abs(x + 4) < 4.6 + (2 if abs(y) < 3 else 0) or abs(x) > 60 or abs(y) > 60:
            continue
        z, turn, l = foot(x, y) + r(0.012, 0.035), r(0, pi), r(0.06, 0.1)
        w, c = l * r(0.5, 0.7), pick(["d9801f", "f3b12c", "c04e1c", "f0c040", "a8551f"])
        curl = r(0.0, 0.035)
        face([(x - l * cos(turn), y - l * sin(turn), z + curl), (x + w * sin(turn), y - w * cos(turn), z),
              (x + l * cos(turn), y + l * sin(turn), z + curl), (x - w * sin(turn), y + w * cos(turn), z)],
             [tint(c, -0.25), c, tint(c, 0.12), c])
    FAM = None
    random.setstate(state)


# --- Beyond the fence: foothill forest, ridges and the falls -----------------------------------
AO = False
wild = {}
for t in outside:
    a, b, c = [Vector(solid[i]) for i in t]
    normal = (b - a).cross(c - a).normalized()
    for i in t:
        if i not in wild:
            wild[i] = []
        wild[i].append(1 - normal.z)
for t in outside:
    a, b, c = [solid[i] for i in t]
    normal = (Vector(b) - Vector(a)).cross(Vector(c) - Vector(a)).normalized()
    middle = [sum(q) / 3 for q in zip(a, b, c)]
    forest, rock, bare = wild_paint(*middle, 1 - normal.z + 0.25)
    n = len(verts)
    verts.extend((a, b, c))
    faces.append((n, n + 1, n + 2))
    stone = tint(rock, 0.1 * field(middle[0], middle[1], 0.11, 3))
    for i, q in zip(t, (a, b, c)):
        center, width = land.STREAM_X, 5
        if q[1] < land.EDGE[2]:
            center, width, _ = land.outlet_section(q[1])
        elif q[1] > land.EDGE[3]:
            center, width, _ = land.pool_section(q[1])
        if q[2] < -0.2 and abs(q[0] - center) < width:
            paint_corner(q, rgb("a08d6b"), BED, 0.1, normal)
        elif bare > 0.5:
            # Bedding planes run through the ridge in pale and dark bands. Drainage lifts its snow line.
            band = field(q[2] * 1.7 + 0.6 * middle[0] * 0.12, middle[1] * 0.02, 0.16, 8)
            paint_corner(q, tint(stone, 0.2 * band), MOUNTAIN, 0.85, normal)
        elif land.trail_distance(q[0], q[1]) < 4.4 and abs(q[0]) < 90:
            paint_corner(q, *ground_paint(*q), normal)  # The trail runs on past the gates.
        else:
            low, _, _ = wild_paint(*q, 0)
            paint_corner(q, mix(low, stone, bare * 0.8), GRASS, 0.5, normal)
random.seed(1204)
planted = []
for i in range(60000):
    if len(planted) >= 1900:
        break
    x, y = offset_box(r(0, 540), abs(random.gauss(0, 1)) * 58 + 1)
    if abs(x + 4) < 7 + (6 if y < 0 else 0):
        continue
    if abs(x) < 95 and land.trail_distance(x, y) < 5.5:
        continue
    z = land.beyond(x, y, hum)
    if z > 34 or field(x, y, 0.028, 19) < -0.2 + r(-0.15, 0.1):
        continue
    if any(abs(x - a) < 3 and hypot(x - a, y - b) < 2.7 for a, b in planted[-700:]):
        continue
    planted.append((x, y))
    h = r(5.5, 11.5)
    dark, body, pale = PINES[int(3 * (0.5 + 0.49 * max(-1, min(1, 2 * field(x, y, 0.02, 5)))))]
    if r(0, 1) < 0.05:
        dark, body, pale = pick(GOLDS)
    left, right, low, high = land.EDGE
    detailed = hypot(max(left - x, 0, x - right), max(low - y, 0, y - high)) < 27
    if land.OUTLET_END <= y < low:
        center, width, _ = land.outlet_section(y)
        clearance = width + 0.3 * h
        if abs(x - center) < clearance:
            # Move the crown back from the new bank without reseeding the surrounding forest.
            x = center + (-clearance if x < center else clearance)
            z = land.beyond(x, y, hum)
    if detailed:
        fir(x, y, z, h, [dark, body, pale])  # Riders come close enough to these to see their boughs.
        continue
    spin = r(0, 1)
    for j, (low, wide, top) in enumerate([(0.1, 0.2, 0.52), (0.33, 0.155, 0.76), (0.56, 0.105, 1.0)]):
        rim = [(x + cos(spin + k * pi / 3) * h * wide * r(0.8, 1.15), y + sin(spin + k * pi / 3) * h * wide * r(0.8, 1.15),
                z + h * (low + r(-0.03, 0.03))) for k in range(6)]
        for k in range(6):
            face([rim[k - 1], rim[k], (x, y, z + h * top)], [mix(dark, body, 0.35)] * 2 + [mix(body, pale, 0.25 + j * 0.25)])
        spin += 0.5
build_verge()
export("Ridge")
# The stream enters over a rock step at the head of the valley.
AO = True
random.seed(60)
top = 8.6
for side in (-1, 1):
    for i in range(26):
        t = i / 25
        x = -4 + side * (3.0 + r(0, 1.2) + t * 9)
        z = (top + 1.6) * (1 - t ** 1.6) * r(0.35, 1)
        BASE = -1
        boulder(x, 71.5 + r(-0.8, 2.6) - t * 2, z - 1.6, r(1.2, 2.3), r(1.1, 1.9), r(1.5, 2.8), pick(["858a8e", "97928a", "777d82"]), True, 17)
for i in range(16):
    boulder(-4 + r(-3.4, 3.4), 74 + r(-0.3, 1), i * 0.55 - 1, r(1.3, 2), 1.4, r(1, 1.7), pick(["6f767b", "7f8488"]), True, 15)
for i in range(9):
    boulder(-4 + r(-3.2, 3.2), 69.5 + r(-1.6, 1), -0.75, r(0.5, 1.1), r(0.5, 0.9), r(0.6, 1.2), pick(STONES))
BASE = 0
export("Cliff")
AO = False
# UV0 of the falls runs down the drop in metres.
columns = 9
for i in range(columns):
    for j in range(8):
        def at(u, v):
            x = -4 + (u / columns - 0.5) * (4.3 + 0.7 * v / 8)
            fall = v / 8
            return (x, 72.6 - 1.5 * fall ** 0.6 - 0.25 * sin(u * 1.9), top - (top + 0.3) * fall ** 1.25)
        start = len(colors)
        quad = [(i, j + 1), (i + 1, j + 1), (i + 1, j), (i, j)]
        face([at(*q) for q in quad], "dff3f4")
        for k, (u, v) in enumerate(quad):
            colors[start + k] = colors[start + k][:4] + (u * 0.5, v * 1.1) + colors[start + k][6:]
export("Falls")
AO = True
# A repeating ten-metre stretch allows the current to wrap outside both banks.
for i in range(26):
    x, y = r(-6.7, -1.3), r(0, 10)
    width, length = r(0.02, 0.06), r(0.3, 1.5)
    c = pick(["77d5cd", "48bdc1", "e0f6e4"])
    for tile in range(-8, 8):  # Tapered glints just beneath the surface.
        v = y + 10 * tile
        face([(x, v - length / 2, -0.19), (x + width / 2, v - length * 0.12, -0.19), (x + width * 0.3, v + length * 0.25, -0.19),
              (x, v + length / 2, -0.19), (x - width / 2, v + length * 0.1, -0.19), (x - width * 0.35, v - length * 0.22, -0.19)], c)
export("Current")
# Cumulus banks beyond the ridges: heaped, sunlit tops on a flat, shaded base.
random.seed(33)
AO = False
for i in range(13):
    a = i * 2 * pi / 13 + r(-0.12, 0.12)
    distance = r(300, 420)
    x, y, z = distance * cos(a), distance * sin(a), r(62, 118)
    size = r(15, 30)
    for j in range(15):
        t = (j / 14 - 0.5) * 2
        w = size * (1.05 - 0.62 * abs(t)) * r(0.62, 1.05)
        along = t * size * 1.9
        lobe(x - sin(a) * along + r(-6, 6), y + cos(a) * along + r(-6, 6), z + max(0, w * r(-0.1, 0.55)), w * 0.8, w * 0.8, w * 0.7,
             lambda up: "fff5df", 2 if w > 14 else 1, 0.07, -0.22)
export("Clouds")

# One translucent sheet over the channel. The material shades depth, foam and glints.
AO = False
def water_edges(y):
    low, high = land.EDGE[2:]
    # Overlap the banks so the terrain, rather than the mesh outline, draws the shoreline.
    if y < low:
        center, width, _ = land.outlet_section(y)
        half = max(width + 1.3, 5.6 - (low - y) * 0.1)
    elif y > high:
        center, width, _ = land.pool_section(y)
        half = max(5.6, width + 1.3)
    else:
        center, half = land.STREAM_X, 5.6
    return (center - half, y, land.STREAM_Z), (center + half, y, land.STREAM_Z)


rows = [*range(land.OUTLET_END, int(land.EDGE[2]) + 1), *range(-55, 56, 11),
        *range(int(land.EDGE[3]), land.POOL_END + 1)]
for low, high in zip(rows, rows[1:]):
    low_left, low_right = water_edges(low)
    high_left, high_right = water_edges(high)
    face([low_left, low_right, high_right, high_left], "48bdc1")
export("Water")
# Meadow plants for instancing, with dark roots that sink into the turf and sunlit tips.
def blade(bx, by, a, h, lean, w, root, tip, bend=True):
    sx, sy = -w * sin(a), w * cos(a)
    half = (bx + lean * 0.34 * cos(a), by + lean * 0.34 * sin(a), h * 0.56)
    end = (bx + lean * cos(a), by + lean * sin(a), h * (0.97 if lean > 0.1 else 1))
    middle = mix(root, tip, 0.5)
    if not bend:
        face([(bx - sx, by - sy, 0), (bx + sx, by + sy, 0), end], [root, root, tip])
        return
    lo = [(bx - sx, by - sy, 0), (bx + sx, by + sy, 0)]
    hi = [(half[0] - sx * 0.72, half[1] - sy * 0.72, half[2]), (half[0] + sx * 0.72, half[1] + sy * 0.72, half[2])]
    face([lo[0], lo[1], hi[1], hi[0]], [root, root, middle, middle])
    face([hi[0], hi[1], end], [middle, middle, tip])


random.seed(9)
for j in range(11):
    a = j * 2.4
    away = 0.02 + 0.013 * j
    blade(away * cos(a), away * sin(a), a + r(-0.5, 0.5), r(0.2, 0.43) * (1.05 - j * 0.03), r(0.05, 0.19), r(0.017, 0.03),
          pick(["4f7d2f", "5b8a35"]), pick(["a9c64c", "bed057", "93b945"]), j % 3 != 2)
export("Tuft")
# Tall seeding grass for banks and glade edges.
for j in range(9):
    a = j * 2.4
    h = r(0.5, 0.84)
    lean = r(0.1, 0.3)
    blade(0.05 * cos(a), 0.05 * sin(a), a, h, lean, 0.018, "5b8a35", "c9c068")
    # Drawn from behind too: a stem that vanished would leave its seed head hanging in the air.
    blade(0.05 * cos(a), 0.05 * sin(a), a, h, lean, -0.018, "5b8a35", "c9c068")
    if j % 2 == 0:
        q = (0.05 * cos(a) + lean * cos(a), 0.05 * sin(a) + lean * sin(a), h * 0.94)
        taper(q[0], q[1], q[2] - 0.07, 0.004, 0.013, 0.05, "9a6f3c", 4, 0.05)
        taper(q[0], q[1], q[2] - 0.01, 0.011, 0.002, 0.1, "c39a58", 4, 0.05)
export("Reed")


def bloom(name, petals, heart, count, size, low, high):
    """A loose clump of stems. Each flower is a tilted cup of separate petals."""
    global FAM
    for j in range(count):
        a, away = j * 2.4, 0.05 + 0.3 * (j / count) ** 0.6
        x, y, h = away * cos(a), away * sin(a), r(low, high)
        lx, ly = x + 0.05 * cos(a), y + 0.05 * sin(a)
        blade(x, y, a, h, 0.05, 0.013, "4b7a2e", "6f9a3c", False)
        blade(x, y, a + 1.9, h * 0.55, 0.1, 0.022, "4b7a2e", "86a946", False)
        FAM = DECO
        c = pick(petals)
        n = 6
        for k in range(n):
            b0, b1 = 2 * pi * k / n + j, 2 * pi * (k + 0.82) / n + j
            bm = (b0 + b1) / 2
            w = size * r(0.88, 1.12)
            inner = (lx, ly, h)
            petal = [inner, (lx + w * 0.72 * cos(b0), ly + w * 0.72 * sin(b0), h + size * 0.22),
                     (lx + w * cos(bm), ly + w * sin(bm), h + size * 0.3), (lx + w * 0.72 * cos(b1), ly + w * 0.72 * sin(b1), h + size * 0.22)]
            face(petal, [tint(c, -0.3), c, tint(c, 0.1), c])
            face(petal[::-1], tint(c, -0.25))
        taper(lx, ly, h, size * 0.24, size * 0.16, size * 0.22, heart, 5)
        FAM = None
    export(name)


bloom("BloomGold", ["ffc42c", "ffd95a", "ffb320"], "b5651d", 8, 0.06, 0.2, 0.42)
bloom("BloomDaisy", ["fbf6e6", "f4ead0"], "f2b52c", 9, 0.052, 0.16, 0.34)
bloom("BloomViolet", ["8d6ae0", "a583ee", "7a55cf"], "f0d9ff", 9, 0.048, 0.22, 0.48)
bloom("BloomPoppy", ["ef5236", "f7743f"], "4a2a2a", 6, 0.075, 0.25, 0.46)
# A fern: arching fronds of paired leaflets.
for j in range(8):
    a = j * 2 * pi / 8 + r(-0.2, 0.2)
    long = r(0.42, 0.62)
    spine = [(long * t * cos(a), long * t * sin(a), 0.42 * sin(t * 2.3) * r(0.95, 1.05)) for t in (0, 0.25, 0.5, 0.75, 1)]
    for k in range(4):
        w = 0.13 * (1 - abs(k - 1) * 0.24)
        p, q = spine[k], spine[k + 1]
        for side in (-1, 1):
            out3 = ((p[0] + q[0]) / 2 - side * w * sin(a), (p[1] + q[1]) / 2 + side * w * cos(a), (p[2] + q[2]) / 2 - 0.03)
            tri = [p, q, out3] if side > 0 else [q, p, out3]
            leaf = mix("3a6b32", "86ab48", k / 4)
            face(tri, [tint(leaf, -0.2), leaf, tint(leaf, 0.15)])
            face(tri[::-1], tint(leaf, -0.3))
export("Fern")
# A rounded shrub with loose leaves and a few berries.
for dx, dy, w in ((0, 0, 0.36), (0.33, 0.1, 0.25), (-0.24, 0.27, 0.27), (-0.06, -0.31, 0.23)):
    shade = lambda up: mix("2c5a31", "8fae48", up * 0.6 + 0.4)
    lobe(dx, dy, w * 0.72, w, w, w * 0.9, shade, 1, 0.14, -0.75)
    leaves(dx, dy, w * 0.72, w, 64, 0.066, shade)
export("Shrub")
# Low-poly spray for hoofbeats: a droplet, a pale puff, trail dust and a ripple ring.
taper(0, 0, -0.04, 0.035, 0.035, 0.08, "eafcff", 5, 0)
export("Droplet")
# Other slices tint and pool the pale puff as foam, so trail dust is its own darker heap.
lobe(0, 0, 0, 0.16, 0.16, 0.13, lambda up: mix("c9a873", "f0d8a6", up * 0.5 + 0.5), 1, 0.12)
export("Puff")
lobe(0, 0, 0, 0.21, 0.21, 0.15, lambda up: mix("9a7a4e", "d0ab76", up * 0.5 + 0.5), 1, 0.14)
export("Dust")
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
# Chimney smoke: twenty-six puffs per cabin, all modelled at the chimney mouth. Alpha holds each puff's
# phase; UV1 and UV2 hold the mouth so the Smoke material can lift, swell and carry each puff
# downwind from the right place.
for x, y in CABINS:
    mouth = (x + 1.5, y + 1, 6.5)
    for i in range(26):
        start = len(colors)
        lobe(*mouth, 0.36, 0.36, 0.32, lambda up: mix("c9c6c6", "f6efe4", up * 0.5 + 0.5), 2, 0.07)
        for k in range(start, len(colors)):
            # Grain unused; UV1 = mouth x, y and UV2 = mouth z (metres, Blender axes).
            colors[k] = colors[k][:3] + (i / 26.0, 0.0, 0.0, mouth[0], mouth[1], mouth[2], 0.0)
export("Smoke")
bpy.ops.wm.save_as_mainfile(filepath=str(out / "PineValley.blend"))
