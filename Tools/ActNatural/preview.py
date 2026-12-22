"""Renders the grazing pose on the real Naqeeb without Unreal.

  blender -b Art/RideNaqeeb/Naqeeb-Bay.blend --python Tools/ActNatural/preview.py -- build/act-natural 0 0  .5 0  1 2

The pairs are "how far down" (0 to 1) and "seconds since grazing began". Writes one PNG a pair.
"""
import math, os, subprocess, sys
import bpy
from mathutils import Matrix, Quaternion, Vector

out, *pairs = sys.argv[sys.argv.index("--") + 1:]
os.makedirs(out, exist_ok=True)
binary = os.path.join(out, "sample")
subprocess.check_call(["c++", "-std=c++20", "-O1", "-ISource/HorseGame", "Tools/ActNatural/main.cpp", "-o", binary])
samples, name = {}, None
for line in subprocess.check_output([binary, *pairs], text=True).splitlines():
    words = line.split()
    if words[0] == "sample":
        name = f"{float(words[1]):.2f}-{float(words[2]):05.2f}"
        samples[name] = {}
    else:
        samples[name][words[0]] = [float(w) for w in words[1:]]

rig = next(o for o in bpy.context.scene.objects if o.type == "ARMATURE")
rig.animation_data_clear()
flip = Matrix.Diagonal((1, -1, 1, 1))  # Unreal mirrors Y

def moves(joints):
    result = {}
    for bone, (x, y, z, w, ax, ay, az, rx, ry, rz) in joints.items():
        turn = Quaternion((w, x, y, z)).to_matrix().to_4x4()
        result[bone] = flip @ Matrix.Translation(Vector((ax, ay, az)) / 100) @ turn @ Matrix.Translation(-Vector((rx, ry, rz)) / 100) @ flip
    return result

def find(bone, table):
    while bone:
        key = bone.name.replace(".", "_")
        if key in table:
            return table[key]
        bone = bone.parent
    return Matrix()

skins = []
for mesh in [o for o in bpy.context.scene.objects if o.type == "MESH" and any(m.type == "ARMATURE" for m in o.modifiers)]:
    groups = {g.index: g.name for g in mesh.vertex_groups}
    for m in [m for m in mesh.modifiers if m.type == "ARMATURE"]:
        mesh.modifiers.remove(m)
    mesh.data = mesh.data.copy()
    skins.append((mesh, groups, [v.co.copy() for v in mesh.data.vertices]))

scene = bpy.context.scene
for o in list(scene.objects):
    if o.type in {"CAMERA", "LIGHT"}:
        o.hide_render = True
bpy.ops.mesh.primitive_plane_add(size=12)
camera = bpy.data.objects.new("PreviewCamera", bpy.data.cameras.new("PreviewCamera"))
scene.collection.objects.link(camera)
scene.camera = camera
sun = bpy.data.objects.new("PreviewSun", bpy.data.lights.new("PreviewSun", "SUN"))
sun.data.energy, sun.rotation_euler = 4, (.7, .3, .6)
scene.collection.objects.link(sun)
scene.render.resolution_x, scene.render.resolution_y = 800, 600
scene.render.resolution_percentage = 100
for name, joints in samples.items():
    table = moves(joints)
    low = 9  # the lowest vertex that belongs mostly to the head
    for mesh, groups, rest in skins:
        into = rig.matrix_world.inverted() @ mesh.matrix_world
        back = into.inverted()
        for v, at in zip(mesh.data.vertices, rest):
            total, place, face = 0, Vector(), 0
            for g in v.groups:
                bone = rig.data.bones.get(groups[g.group])
                if bone and g.weight > 0:
                    place += g.weight * (find(bone, table) @ (into @ at))
                    total += g.weight
                    face += g.weight if bone.name == "Head" else 0
            if total:
                place /= total
                v.co = back @ place
                if face > .5 * total:
                    low = min(low, place.z)
        mesh.data.update()
    print(f"{name}: the muzzle is {low * 100:.1f} cm up")
    for view, at, look in (("side", (-.6, -6, 1.1), (-.2, 0, .9)), ("front", (-4.6, -3, 1.7), (-.6, 0, .75))):
        camera.location = at
        camera.rotation_euler = (Vector(look) - Vector(at)).to_track_quat("-Z", "Y").to_euler()
        scene.render.filepath = os.path.abspath(os.path.join(out, f"{name}-{view}.png"))
        bpy.ops.render.render(write_still=True)
