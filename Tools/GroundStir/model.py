"""Loose things a horse can kick, and the dust it raises, in metres. Exports to build/GroundStir.

blender -b --python-exit-code 1 -P Tools/GroundStir/model.py

Long pieces lie along X, as Source/HorseGame/Features/GroundStir/Stir.h expects, and their sizes match
its forms. In a running Blender, exec this file inside a new scene: it only adds objects.
"""

import random
from math import cos, pi, sin
from pathlib import Path

import bmesh
import bpy
from mathutils import Matrix, Vector, noise

random.seed(77)
out = (Path(__file__).resolve().parents[2] if "__file__" in globals() else Path.cwd()) / "build" / "GroundStir"
out.mkdir(parents=True, exist_ok=True)
r = random.uniform


def rgb(c):
    return [v / 255 for v in bytes.fromhex(c)]


def mix(a, b, t):
    t = max(0, min(1, t))
    return [p + (q - p) * t for p, q in zip(rgb(a), rgb(b))]


class Piece:
    """Flat faces, each with its own paint. Alpha marks what the material may recolour."""

    def __init__(self):
        self.verts, self.faces, self.paint = [], [], []

    def face(self, points, color, alpha=0.0, wobble=0.08):
        color = rgb(color) if isinstance(color, str) else color
        k = 1 + r(-wobble, wobble)
        n = len(self.verts)
        self.verts.extend(tuple(p) for p in points)
        self.faces.append(tuple(range(n, len(self.verts))))
        self.paint.append((*[min(1, v * k) ** 1.42 for v in color], alpha))

    def ball(self, detail, shape, paint):
        """A lumpy ball: shape(unit direction) gives the point, paint(centre, normal) its colour."""
        bm = bmesh.new()
        bmesh.ops.create_icosphere(bm, subdivisions=detail, radius=1)
        for v in bm.verts:
            v.co = shape(v.co.normalized())
        bm.normal_update()
        for f in bm.faces:
            color, alpha = paint(f.calc_center_median(), f.normal)
            self.face([v.co.copy() for v in f.verts], color, alpha)
        bm.free()

    def tube(self, rings, paint):
        """Rings are lists of points, first and last closed."""
        for a, b in zip(rings, rings[1:]):
            for i in range(len(a)):
                j = (i + 1) % len(a)
                self.face([a[i], a[j], b[j], b[i]], paint)
        self.face(rings[0][::-1], paint)
        self.face(rings[-1], paint)

    def make(self, name, smooth=False):
        mesh = bpy.data.meshes.new(name)
        mesh.from_pydata(self.verts, [], self.faces)
        attr = mesh.color_attributes.new(name="Paint", type="BYTE_COLOR", domain="CORNER")
        for poly, color in zip(mesh.polygons, self.paint):
            for loop in poly.loop_indices:
                attr.data[loop].color_srgb = color
        if smooth:
            bm = bmesh.new()
            bm.from_mesh(mesh)
            bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-5)
            bm.to_mesh(mesh)
            bm.free()
            mesh.shade_smooth()
        obj = bpy.data.objects.new(name, mesh)
        bpy.context.collection.objects.link(obj)
        return obj


def ring(x, radius, sides, turn=0.0, squash=1.0, dy=0.0, dz=0.0):
    return [Vector((x, dy + radius * cos(turn + 2 * pi * i / sides), dz + radius * squash * sin(turn + 2 * pi * i / sides)))
            for i in range(sides)]


def cone():
    """A pine cone: a dark core with rows of open scales, tip toward +X."""
    p = Piece()
    p.tube([ring(-0.052, 0.016, 7), ring(-0.03, 0.028, 7), ring(0.02, 0.022, 7), ring(0.066, 0.004, 7)], "4a3020")
    rows = 7
    for k in range(rows):
        t = k / (rows - 1)
        x = -0.052 + 0.104 * t
        girth = 0.043 * (sin(pi * (0.2 + 0.72 * t)) ** 0.7)
        count = 8 if k < 5 else 6
        for i in range(count):
            a = 2 * pi * (i + 0.5 * (k % 2)) / count
            axis = Vector((0, cos(a), sin(a)))
            side = Vector((0, -sin(a), cos(a))) * (girth * 1.75 * pi / count)
            root = Vector((x, 0, 0)) + axis * girth * 0.42
            lip = Vector((x + 0.015 - 0.004 * t, 0, 0)) + axis * girth * r(0.96, 1.06)
            edge = Vector((x + 0.021, 0, 0)) + axis * girth * 0.88
            top = mix("7a5233", "a87a4c", r(0.1, 0.9))
            p.face([root - side * 0.6, root + side * 0.6, lip + side, lip - side], top)
            p.face([lip - side, lip + side, edge + side * 0.55, edge - side * 0.55], "c49a68")
            p.face([edge - side * 0.55, edge + side * 0.55, root + side * 0.5, root - side * 0.5], "3e281a")
    return p.make("Cone")


def pebble():
    p = Piece()
    size = Vector((0.049, 0.037, 0.029))

    def shape(d):
        q = d * (1 + 0.2 * noise.noise(d * 1.7 + Vector((3, 7, 1))))
        # Broad planes, like the valley's rocks.
        q = Vector(max(-0.8, min(0.8, c)) for c in q)
        return Vector((q.x * size.x, q.y * size.y, q.z * size.z)) * 1.15

    p.ball(1, shape, lambda c, n: (mix("6f6a63", "b3aa9a", 0.5 + 0.4 * n.z + r(-0.1, 0.1)), 0))
    return p.make("Pebble")


def stick():
    p = Piece()
    xs = [-0.185, -0.1, -0.01, 0.08, 0.15, 0.187]
    bend = [(0.008, 0.0), (-0.004, 0.003), (-0.012, 0.001), (0.001, -0.002), (0.012, 0.002), (0.018, 0.004)]
    girth = [0.011, 0.0145, 0.013, 0.012, 0.009, 0.005]
    p.tube([ring(x, g, 5, 0.4 * i, 1, *b) for i, (x, b, g) in enumerate(zip(xs, bend, girth))], "6d4b34")
    # A broken twig on one side.
    root, tip = Vector((0.03, -0.006, 0.004)), Vector((0.09, 0.052, 0.012))
    way = (tip - root).normalized()
    side = way.cross(Vector((0, 0, 1))).normalized()
    up = side.cross(way)
    rings = [[at + (side * cos(2 * pi * i / 4) + up * sin(2 * pi * i / 4)) * g for i in range(4)]
             for at, g in ((root, 0.008), (tip, 0.004))]
    p.tube(rings, "7c573c")
    # Pale wood where the ends snapped.
    for x, b, g, s in ((xs[0], bend[0], girth[0], -1), (tip.x, (tip.y, tip.z), 0.004, 1)):
        p.face([(x + s * 0.0006, b[0] + g * 0.8 * cos(s * a), b[1] + g * 0.8 * sin(s * a)) for a in (0, 1.6, 3.1, 4.7)], "d2ab7c")
    return p.make("Stick")


def leaf():
    """A curled birch leaf, folded along its rib. Both sides are painted."""
    p = Piece()
    outline = [(-0.042, 0.0), (-0.024, 0.021), (0.0, 0.026), (0.022, 0.015), (0.045, 0.0)]
    rise = lambda x, y: 0.32 * abs(y) + 3.2 * x * x
    for s in (1, -1):
        for (x0, y0), (x1, y1) in zip(outline, outline[1:]):
            points = [Vector((x0, 0, rise(x0, 0))), Vector((x1, 0, rise(x1, 0))), Vector((x1, s * y1, rise(x1, y1))),
                      Vector((x0, s * y0, rise(x0, y0)))]
            points = [q for i, q in enumerate(points) if all((q - o).length > 1e-5 for o in points[:i])]
            if s < 0:
                points.reverse()
            color = mix("c8862c", "eebf4a", r(0, 1))
            p.face(points, color)
            p.face([q - Vector((0, 0, 0.0008)) for q in reversed(points)], mix("a86f2a", "cf9c42", r(0, 1)))
    p.tube([ring(-0.062, 0.0012, 3, 0, 1, 0, 0.012), ring(-0.04, 0.0016, 3, 0, 1, 0, 0.005)], "8a5a2c")
    return p.make("Leaf")


def clod():
    """Soil a hoof tears out. Alpha marks the turf, which the material paints as grass or as soil."""
    p = Piece()

    def shape(d):
        q = d * (0.031 + 0.013 * noise.noise(d * 2.3 + Vector((9, 2, 5))))
        q.z = min(q.z, 0.017)
        return q

    p.ball(1, shape, lambda c, n: (mix("5a3d28", "86603f", 0.5 + 0.45 * n.z), 1.0 if n.z > 0.4 else 0.0))
    for _ in range(9):  # Torn grass stands up from the top.
        a, d = r(0, 2 * pi), r(0, 0.026)
        base = Vector((cos(a) * d, sin(a) * d, 0.015))
        lean = Vector((r(-0.014, 0.014), r(-0.014, 0.014), r(0.02, 0.038)))
        side = Vector((cos(a + 1.3), sin(a + 1.3), 0)) * 0.0042
        for tri in ([base - side, base + side, base + lean], [base + side, base - side, base + lean]):
            p.face(tri, mix("4f7a34", "9fbe58", r(0.2, 1)), 1.0)
    return p.make("Clod")


def billow():
    """Half a metre of dust. Smooth normals let the material thin it toward its outline."""
    p = Piece()

    def shape(d):
        lump = 1 + 0.42 * noise.noise(d * 1.25 + Vector((4, 1, 8))) + 0.16 * noise.noise(d * 3.1)
        return Vector((d.x * 0.5 * lump, d.y * 0.44 * lump, d.z * (0.36 if d.z > 0 else 0.16) * lump))

    p.ball(2, shape, lambda c, n: (mix("a5865c", "dcbf90", 0.5 + 0.5 * n.z), 0))
    return p.make("Billow", smooth=True)


PIECES = [cone, pebble, stick, leaf, clod, billow]


def export(obj):
    bpy.ops.object.select_all(action="DESELECT")
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    bpy.ops.export_scene.fbx(filepath=str(out / (obj.name.split(".")[0] + ".fbx")), use_selection=True, mesh_smooth_type="FACE",
                             axis_forward="-Y", axis_up="Z", colors_type="SRGB")


if __name__ == "__main__":
    bpy.ops.wm.read_factory_settings(use_empty=True)
    for build in PIECES:
        export(build())
