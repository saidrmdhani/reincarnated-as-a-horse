"""Build the weather meshes in metres and export them to build/Weather.

blender -b --python-exit-code 1 -P Tools/Weather/model.py

Precipitation: 3,600 tiny quads. Every vertex carries its streak's pivot (UV1 xy, UV2 x), a random
phase (UV2 y) and its corner (UV0). The RainFall and SnowFall materials wrap each pivot into a
lattice around the camera and stretch it along the wind, so the mesh never moves through the world.
Hoofprint: a shallow crescent decal mesh, instanced by the HoofMarks pool.
"""

import bpy, bmesh, random
from math import cos, sin, pi
from pathlib import Path

bpy.ops.wm.read_factory_settings(use_empty=True)
out = Path.cwd() / "build" / "Weather"
out.mkdir(parents=True, exist_ok=True)
random.seed(1931)
SIZE = (24.0, 24.0, 16.0)  # Unreal: 2400 x 2400 x 1600 cm


def export(name, verts, faces, uvs, colors=None):
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(verts, [], faces)
    layers = [mesh.uv_layers.new(name="UV%d" % i) for i in range(len(uvs))]
    for layer, per_vertex in zip(layers, uvs):
        for poly in mesh.polygons:
            for loop in poly.loop_indices:
                layer.data[loop].uv = per_vertex[mesh.loops[loop].vertex_index]
    if colors:
        attr = mesh.color_attributes.new(name="Paint", type="BYTE_COLOR", domain="POINT")
        for a, c in zip(attr.data, colors):
            a.color_srgb = c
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
    return obj


verts, faces, uv0, uv1, uv2 = [], [], [], [], []
for i in range(3600):
    p = [random.uniform(-0.5, 0.5) * s for s in SIZE]
    phase = (i + random.random()) / 3600.0  # Evenly spread so density follows intensity smoothly.
    n = len(verts)
    for cx, cy in [(-1, 0), (1, 0), (1, 1), (-1, 1)]:
        # A real, non-degenerate quad so import keeps it. The material rebuilds the true shape.
        verts.append((p[0] + cx * 0.005, p[1], p[2] + cy * 0.01))
        uv0.append((cx, cy))
        uv1.append((p[0] / SIZE[0] + 0.5, p[1] / SIZE[1] + 0.5))
        uv2.append((p[2] / SIZE[2] + 0.5, phase))
    faces.append((n, n + 1, n + 2, n + 3))
export("Precipitation", verts, faces, [uv0, uv1, uv2])

# A hoofprint: an oval cup with a crescent rim of displaced soil. Alpha marks the rim.
bpy.ops.object.select_all(action="SELECT")
bpy.ops.object.delete()
verts, faces, uv0, colors = [], [], [], []
rings = [(0.0, 0.1), (0.45, 0.1), (0.8, 0.15), (1.0, 0.35), (1.18, 0.9), (1.35, 0.15)]
segments = 14
verts.append((0, 0, 0.001))
uv0.append((0.5, 0.5))
colors.append((0.0, 0.0, 0.0, 0.0))
for r, z in rings[1:]:
    for j in range(segments):
        a = 2 * pi * j / segments
        # Hoof-shaped: wider at the toe (+X), open crescent at the heel.
        x, y = cos(a) * 0.065 * r, sin(a) * 0.055 * r
        verts.append((x, y, z * 0.01))
        uv0.append((0.5 + x / 0.18, 0.5 + y / 0.18))
        rim = 1.0 if r > 1.05 else 0.0
        colors.append((r / 1.35, 0.0, 0.0, rim))
for j in range(segments):
    faces.append((0, 1 + j, 1 + (j + 1) % segments))
for k in range(len(rings) - 2):
    a0, b0 = 1 + k * segments, 1 + (k + 1) * segments
    for j in range(segments):
        j1 = (j + 1) % segments
        faces.append((a0 + j, b0 + j, b0 + j1, a0 + j1))
export("Hoofprint", verts, faces, [uv0], colors)

# The overcast: an inward hemisphere the Overcast material fades in under thick cloud.
bpy.ops.object.select_all(action="SELECT")
bpy.ops.object.delete()
verts, faces, uv0 = [], [], []
rows, cols = 10, 36
for i in range(rows + 1):
    e = (pi / 2) * i / rows - 0.12  # dip a little below the horizon
    for j in range(cols):
        a = 2 * pi * j / cols
        verts.append((10 * cos(e) * cos(a), 10 * cos(e) * sin(a), 10 * sin(e)))
        uv0.append((j / cols, i / rows))
for i in range(rows):
    for j in range(cols):
        a, b = i * cols + j, i * cols + (j + 1) % cols
        faces.append((a, a + cols, b + cols, b))  # wound to face inward
export("Overcast", verts, faces, [uv0])
print("WEATHER MESHES", out)
