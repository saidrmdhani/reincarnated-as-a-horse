"""The meadow's creatures in parts, in metres. Exports to build/MeadowLife.

blender -b --python-exit-code 1 -P Tools/MeadowLife/model.py

Every creature faces +X. Each part's origin is the joint it turns about, where
Source/HorseGame/Features/MeadowLife/Meadow.h puts it. Paint alpha is a zone the material can recolour:
0 keeps the paint, 0.25 to 1 take the four tones of the creature's palette and use the paint as a shade.
In a running Blender, call `study()` after exec to stand the creatures up in a new scene.
"""

import importlib.util
import sys
from math import cos, pi, sin
from pathlib import Path

import bpy
from mathutils import Matrix, Vector

root = Path(__file__).resolve().parents[2] if "__file__" in globals() else Path.cwd()
spec = importlib.util.spec_from_file_location("stir_model", root / "Tools" / "GroundStir" / "model.py")
stir = importlib.util.module_from_spec(spec)
spec.loader.exec_module(stir)
r = stir.r
CM = 0.01
COAT, BELLY, CAP, WING = 0.25, 0.5, 0.75, 1.0  # zones, in palette order


class Part(stir.Piece):
    """Works in centimetres."""

    def flat(self, points, color, zone=0.0, wobble=0.07):
        self.face([Vector(p) * CM for p in points], color, zone, wobble)

    def sheet(self, points, color, zone=0.0, under=None, thick=0.08):
        """A thin plate, painted on both sides."""
        points = [Vector(p) for p in points]
        n = (points[1] - points[0]).cross(points[2] - points[0]).normalized() * thick
        self.flat([p + n for p in points], color, zone)
        self.flat([p - n for p in reversed(points)], under or color, zone)

    def loft(self, stations, sides, paint, turn=0.0):
        """A body through rings (x, z, half width, half height). paint(centre, normal, ring) -> color, zone."""
        rings = []
        for x, z, w, h in stations:
            rings.append([Vector((x, w * cos(a), z + h * sin(a)))
                          for a in (turn + 2 * pi * (i + 0.5) / sides for i in range(sides))])
        middle = [sum(ring, Vector()) / sides for ring in rings]
        for k, (a, b) in enumerate(zip(rings, rings[1:])):
            for i in range(sides):
                j = (i + 1) % sides
                corners = [a[i], a[j], b[j], b[i]]
                # Two triangles each, so the facets stay flat and catch the light separately.
                for tri in ((0, 1, 2), (0, 2, 3)) if (i + k) % 2 else ((0, 1, 3), (1, 2, 3)):
                    points = [corners[t] for t in tri]
                    n = (points[1] - points[0]).cross(points[2] - points[0])
                    if n.length < 1e-6:
                        continue
                    c = sum(points, Vector()) / 3
                    if n.dot(c - (middle[k] + middle[k + 1]) / 2) < 0:
                        points.reverse()
                        n = -n
                    self.flat(points, *paint(c, n.normalized(), k))
        for ring, m, way in ((rings[0], middle[0], -1), (rings[-1], middle[-1], 1)):
            if (ring[0] - m).length > 0.05:
                points = ring if way > 0 else ring[::-1]
                self.flat(points, *paint(m, Vector((way, 0, 0)), 0 if way < 0 else len(rings) - 2))


def shade(n, low=0.40, high=0.62):
    """Zones are painted as a grey the palette multiplies: 0.5 is the palette's own tone."""
    v = low + (high - low) * (0.5 + 0.5 * n.z)
    return [v, v, v]


# Songbird: a round finch about 19 cm long. The wagtail in the palette stretches the tail.


def bird_body():
    """Origin at the hips."""
    p = Part()

    def paint(c, n, k):
        if n.z < -0.75 and c.x < 0.5:
            return [0.6, 0.6, 0.58], 0.0  # white under the tail
        return shade(n), BELLY if n.z < 0.2 and c.x > -3.2 else COAT

    p.loft([(-6.2, 1.5, 0.5, 0.5), (-4.4, 1.5, 1.9, 1.7), (-1.8, 1.5, 3.4, 3.2), (1.2, 1.9, 3.9, 3.8),
            (3.6, 2.9, 3.1, 3.2), (5.0, 3.8, 2.0, 2.1)], 8, paint)
    return p.make("BirdBody")


def bird_head():
    """Origin at the neck."""
    p = Part()

    def paint(c, n, k):
        return shade(n), CAP if n.z > 0.05 or c.x < 0.2 else BELLY

    p.loft([(-1.7, 0.6, 1.0, 1.1), (-0.6, 1.4, 2.4, 2.4), (1.3, 1.9, 2.75, 2.6), (3.0, 1.9, 2.0, 1.9), (3.9, 1.7, 0.95, 0.95)], 8, paint)
    # A short seed beak, dark above.
    tip = (6.5, 0, 1.35)
    ring = [(3.7, 0.85, 1.7), (3.7, 0, 2.45), (3.7, -0.85, 1.7), (3.7, 0, 0.95)]
    for i in range(4):
        p.flat([ring[(i + 1) % 4], ring[i], tip], "59606b" if i < 2 else "8b8f94")
    for s in (1, -1):  # An eye with a pale ring reads from a few metres.
        at, out = Vector((2.45, s * 2.12, 2.55)), Vector((0.42, s * 0.88, 0.2)).normalized()
        side = out.cross(Vector((0, 0, 1))).normalized()
        up = side.cross(out)
        for radius, lift, color in ((0.78, 0.1, "e9dcc2"), (0.6, 0.2, "17120f")):
            points = [at + out * lift + (side * cos(2 * pi * i / 6) + up * sin(2 * pi * i / 6)) * radius for i in range(6)]
            if (points[1] - points[0]).cross(points[2] - points[0]).dot(out) < 0:
                points.reverse()
            p.flat(points, color)
        glint = at + out * 0.26 + up * 0.2 + side * 0.12
        tri = [glint + up * 0.2, glint - side * 0.17 - up * 0.1, glint + side * 0.17 - up * 0.1]
        if (tri[1] - tri[0]).cross(tri[2] - tri[0]).dot(out) < 0:
            tri.reverse()
        p.flat(tri, "ffffff", 0, 0)
    return p.make("BirdHead")


def bird_wing(side, name):
    """Origin at the shoulder, spread along Y. The hand feathers sweep back to a point."""
    p = Part()
    lead = [(1.4, 0.0), (2.1, 2.8), (1.9, 5.6), (0.0, 9.4), (-3.4, 12.6)]
    trail = [(-3.7, 0.0), (-4.2, 2.8), (-4.0, 5.6), (-4.3, 8.4), (-4.4, 11.4)]
    bar = 0.42
    camber = lambda y: 0.5 * sin(pi * min(1, y / 11)) - 0.012 * y * y * 0.3
    v = lambda q: (q[0], side * q[1], camber(q[1]))
    mixed = lambda a, b, t: (a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t)
    for i in range(4):
        a, b, c, d = lead[i], lead[i + 1], trail[i + 1], trail[i]
        ab, dc = mixed(a, d, bar), mixed(b, c, bar)
        ab2, dc2 = mixed(a, d, bar + 0.17), mixed(b, c, bar + 0.17)
        rows = [([a, b, dc, ab], [0.52] * 3, COAT if i < 2 else WING), ([ab, dc, dc2, ab2], "ece6d6" if i < 3 else [0.5] * 3, 0 if i < 3 else WING),
                ([ab2, dc2, c, d], [0.46] * 3, WING)]
        for quad, color, zone in rows:
            points = [v(q) for q in quad]
            if side < 0:
                points.reverse()
            points = [q for k, q in enumerate(points) if all((Vector(q) - Vector(o)).length > 1e-4 for o in points[:k])]
            p.sheet(points[::-1], color, zone, "b9b1a4" if zone else None)
    return p.make(name)


def bird_tail():
    """Origin at the root, two fanned halves with white outer feathers."""
    p = Part()
    for s in (1, -1):
        quads = [([(0.6, 0, 0.12), (0.6, s * 0.9, 0), (-7.4, s * 1.25, 0), (-6.7, 0, 0.12)], [0.44] * 3, WING),
                 ([(0.6, s * 0.9, 0), (0.2, s * 1.1, -0.05), (-7.0, s * 1.9, -0.1), (-7.4, s * 1.25, 0)], "ece8dc", 0)]
        for quad, color, zone in quads:
            points = quad if s < 0 else quad[::-1]
            p.sheet(points, color, zone, "a59d92" if zone else None)
    return p.make("BirdTail")


def bird_leg():
    """Origin at the hip, 4.2 down to the toes."""
    p = Part()
    tube = lambda a, b, ra, rb: p.tube([[(Vector(at) + Vector((cos(t) * g, sin(t) * g, 0))) * CM for t in (0.5, 2.6, 4.7)]
                                        for at, g in ((a, ra), (b, rb))], "8c5f45")
    tube((0, 0, 0.6), (-0.5, 0, -1.6), 0.5, 0.24)
    tube((-0.5, 0, -1.6), (0, 0, -4.1), 0.22, 0.2)
    for x, y in ((1.7, 0), (1.3, 0.8), (1.3, -0.8), (-1.3, 0)):
        side = Vector((-y, x, 0)).normalized() * 0.17
        a, b = Vector((0, 0, -4.05)), Vector((x, y, -4.15))
        p.flat([a - side, a + side, b], "8c5f45") if side.cross(b - a).z > 0 else p.flat([a + side, a - side, b], "8c5f45")
    return p.make("BirdLeg")


# Hare: long ears, long feet, about 56 cm.


def hare_paint(c, n, k):
    return (shade(n, 0.55, 0.72), BELLY) if n.z < -0.45 else (shade(n, 0.36, 0.60), COAT)


def hare_rump():
    """Origin at mid spine. Holds the haunches."""
    p = Part()
    p.loft([(-23.5, -3.5, 2.2, 3.0), (-20.5, -1.8, 6.2, 7.4), (-14.5, -0.4, 8.0, 9.4), (-7, 0.4, 7.2, 8.6), (0, 0.3, 6.2, 7.2), (4, -0.2, 5.4, 6.2)],
           8, hare_paint)
    for s in (1, -1):  # The big muscle of the thigh stands proud of the flank.
        rings = []
        for x, z, h, out in ((-20.5, -4.6, 1.2, 6.0), (-17.5, -4.2, 5.2, 8.3), (-12.0, -4.6, 6.6, 8.9), (-7.0, -6.2, 4.2, 7.6), (-4.6, -7.4, 1.0, 6.0)):
            rings.append([Vector((x, s * o, z + dz)) for o, dz in ((2.0, h), (out, h * 0.45), (out, -h * 0.5), (2.0, -h))])
        for k, (a, b) in enumerate(zip(rings, rings[1:])):
            for i in range(3):
                quad = [a[i], a[i + 1], b[i + 1], b[i]]
                n = (quad[1] - quad[0]).cross(quad[2] - quad[0]).normalized()
                if n.y * s < 0 and i == 1 or i == 0 and n.z < 0 or i == 2 and n.z > 0:
                    quad.reverse()
                    n = -n
                p.flat(quad, shade(n, 0.40, 0.60), COAT)
    return p.make("HareRump")


def hare_chest():
    """Origin at mid spine, forward to the neck."""
    p = Part()
    p.loft([(-3, 0, 5.4, 6.4), (3, 0.2, 5.9, 6.9), (9, 0.2, 5.7, 7.0), (13.5, 1.6, 4.4, 5.8), (17, 4.2, 3.2, 4.2), (18.5, 5.4, 2.2, 2.8)], 8, hare_paint)
    return p.make("HareChest")


def hare_head():
    """Origin at the back of the skull."""
    p = Part()

    def paint(c, n, k):
        if c.x > 7.4 and n.z < 0.3:
            return shade(n, 0.6, 0.72), BELLY
        return hare_paint(c, n, k)

    p.loft([(-2.4, 0.2, 2.6, 2.8), (0, 1.0, 4.2, 4.4), (3.6, 1.2, 4.3, 4.4), (6.6, 0.4, 3.6, 3.7), (8.6, -0.4, 2.9, 2.8), (9.8, -0.8, 1.7, 1.7)], 8, paint)
    p.flat([(9.85, 0.75, 0.1), (9.85, -0.75, 0.1), (10.2, 0, -0.9)], "2b201c")
    for s in (1, -1):
        at, out = Vector((4.3, s * 3.85, 2.1)), Vector((0.25, s, 0.12)).normalized()
        side = out.cross(Vector((0, 0, 1))).normalized()
        up = side.cross(out)
        for rx, rz, lift, color in ((1.65, 1.35, 0.12, "e6cfa6"), (1.2, 1.05, 0.24, "20130b")):
            points = [at + out * lift + side * cos(2 * pi * i / 7) * rx + up * sin(2 * pi * i / 7) * rz for i in range(7)]
            if (points[1] - points[0]).cross(points[2] - points[0]).dot(out) < 0:
                points.reverse()
            p.flat(points, color)
        glint = at + out * 0.3 + up * 0.4
        tri = [glint + up * 0.32, glint - side * 0.28 - up * 0.1, glint + side * 0.28 - up * 0.1]
        if (tri[1] - tri[0]).cross(tri[2] - tri[0]).dot(out) < 0:
            tri.reverse()
        p.flat(tri, "ffffff", 0, 0)
    return p.make("HareHead")


def hare_ear():
    """Origin at the root, standing up along Z, the hollow facing forward, a black tip."""
    p = Part()
    rows = [(0, 1.0, 0.9), (3.5, 2.0, 1.0), (8.0, 2.2, 0.7), (12.0, 1.5, 0.4), (14.8, 0.15, 0.1)]
    for (z0, w0, d0), (z1, w1, d1) in zip(rows, rows[1:]):
        tip = z1 > 13
        for s in (1, -1):
            back = [(-d0, 0, z0), (0, s * w0, z0), (0, s * w1, z1), (-d1, 0, z1)]
            if s > 0:
                back.reverse()
            p.flat(back, "2c211c" if tip else [0.5] * 3, 0 if tip else COAT)
            front = [(-d0 * 0.7, 0, z0), (0.1, s * w0 * 0.92, z0), (0.1, s * w1 * 0.92, z1), (-d1 * 0.7, 0, z1)]
            if s < 0:
                front.reverse()
            p.flat(front, "3a2a24" if tip else "c79a86")
    return p.make("HareEar")


def hare_foreleg():
    """Origin at the elbow, 13 down."""
    p = Part()
    rings = [[(Vector((x + g * 1.15 * cos(t), g * sin(t), z))) * CM for t in (0.8, 2.4, 3.9, 5.5)]
             for x, z, g in ((0, 1.5, 2.6), (-0.4, -4, 1.75), (0.1, -10.5, 1.2), (1.0, -12.2, 1.5), (1.4, -13, 1.35))]
    for k, (a, b) in enumerate(zip(rings, rings[1:])):
        for i in range(4):
            j = (i + 1) % 4
            p.face([a[j], a[i], b[i], b[j]], [0.52] * 3 if k < 2 else [0.62] * 3, COAT)
    p.face(rings[0], [0.5] * 3, COAT)
    p.face(rings[-1][::-1], [0.5] * 3, COAT)
    return p.make("HareForeleg")


def hare_hindleg():
    """Origin at the hock's top, a shank down and a long foot forward: 9 down, the foot 13 long."""
    p = Part()
    shank = [(0.8, 1.5, 2.6, 2.2), (-2.6, -4.0, 1.9, 1.7), (-4.6, -7.4, 1.6, 1.6)]
    rings = [[Vector((x + w * cos(t), h * sin(t), z)) * CM for t in (0.8, 2.4, 3.9, 5.5)] for x, z, w, h in shank]
    for a, b in zip(rings, rings[1:]):
        for i in range(4):
            j = (i + 1) % 4
            p.face([a[j], a[i], b[i], b[j]], [0.5] * 3, COAT)
    foot = [(-6.4, -7.7, 1.1, 1.2), (-4.0, -7.6, 1.7, 1.4), (3.5, -7.9, 1.75, 1.1), (7.0, -8.2, 1.2, 0.75)]
    p.loft(foot, 6, lambda c, n, k: (shade(n, 0.55, 0.7), COAT if n.z > -0.2 else BELLY))
    return p.make("HareHindleg")


def hare_scut():
    """Origin at the root of the tail: white below, dark on top."""
    p = Part()
    p.loft([(0.8, -0.4, 1.3, 1.4), (-1.6, 0.6, 2.6, 2.8), (-4.0, 2.2, 2.5, 2.7), (-5.6, 3.8, 1.1, 1.2)], 6,
           lambda c, n, k: ("fbf6ea", 0) if n.z < 0.62 else ("4b3a2e", 0))
    return p.make("HareScut")


# Butterfly: about 9 cm across.


def butterfly_body():
    p = Part()
    p.loft([(-1.9, 0, 0.1, 0.1), (-1.0, 0, 0.24, 0.24), (0.3, 0.05, 0.3, 0.32), (0.9, 0.08, 0.34, 0.34), (1.35, 0.08, 0.12, 0.12)], 5,
           lambda c, n, k: ("2b2422", 0))
    for s in (1, -1):
        a, b = Vector((1.25, s * 0.1, 0.2)), Vector((2.6, s * 0.95, 0.95))
        side = Vector((0.03, -0.03 * s, 0.05))
        p.sheet([a - side, a + side, b + side, b - side], "2b2422", 0, None, 0.02)
    return p.make("ButterflyBody")


def butterfly_wing(side, name):
    """Origin at the body, spread along Y: a big forewing and a round hindwing with a dark edge."""
    p = Part()
    fore = [(0.75, 0.15), (2.5, 2.0), (3.1, 3.9), (2.2, 4.6), (0.4, 3.9), (-0.2, 0.3)]
    hind = [(0.1, 0.2), (0.3, 3.3), (-0.9, 3.8), (-2.3, 3.0), (-2.7, 1.6), (-1.2, 0.2)]
    for outline, z in ((fore, 0.05), (hind, 0.0)):
        middle = Vector((sum(q[0] for q in outline) / 6, sum(q[1] for q in outline) / 6))
        root_point = Vector(outline[0]).lerp(Vector(outline[-1]), 0.5)
        inner = [root_point.lerp(Vector(q), 0.8) for q in outline]
        put = lambda q, up=0.0: (q[0], side * q[1], z + up)
        turn = (lambda pts: pts) if side < 0 else (lambda pts: pts[::-1])
        for a, b, ia, ib in zip(outline, outline[1:], inner, inner[1:]):
            p.sheet(turn([put(ia), put(a), put(b), put(ib)]), [0.5] * 3, CAP, None, 0.02)
            p.sheet(turn([put(root_point), put(ia), put(ib)]), [0.52] * 3, COAT, None, 0.02)
        spot = middle.lerp(Vector(outline[2]), 0.45)
        points = [put(spot + Vector((cos(t), sin(t))) * 0.36, 0.035) for t in (0, 1.26, 2.51, 3.77, 5.03)]
        p.flat(points if side > 0 else points[::-1], [0.5] * 3, WING)
    return p.make(name)


PIECES = {
    "BirdBody": bird_body, "BirdHead": bird_head, "BirdWingL": lambda: bird_wing(1, "BirdWingL"), "BirdWingR": lambda: bird_wing(-1, "BirdWingR"),
    "BirdTail": bird_tail, "BirdLeg": bird_leg, "HareRump": hare_rump, "HareChest": hare_chest, "HareHead": hare_head, "HareEar": hare_ear,
    "HareForeleg": hare_foreleg, "HareHindleg": hare_hindleg, "HareScut": hare_scut, "ButterflyBody": butterfly_body,
    "ButterflyWingL": lambda: butterfly_wing(1, "ButterflyWingL"), "ButterflyWingR": lambda: butterfly_wing(-1, "ButterflyWingR"),
}

if __name__ == "__main__":
    bpy.ops.wm.read_factory_settings(use_empty=True)
    stir.out = root / "build" / "MeadowLife"
    stir.out.mkdir(parents=True, exist_ok=True)
    for build in PIECES.values():
        stir.export(build())
