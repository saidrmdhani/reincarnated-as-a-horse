"""Render one moment in George's yard with the shipped triangles, beside Naqeeb for scale.

Run Tools/George/build.sh first, then:
  build/george/sample build/george/feed.txt Feed Pour 1.5 3
  blender -b Art/RideNaqeeb/Naqeeb-Bay.blend --python-exit-code 1 -P Tools/George/preview.py -- build/george/feed.txt OUT.png [camera] [grey]
Cameras: front, side, back, face (close on George), play (the rider's view from the west), yard (the
whole yard from the path) and top. This is Blender's lighting. It does not replace the rendered
gameplay check in Unreal.
"""

import math
import sys
from pathlib import Path

import bpy
from mathutils import Matrix, Vector

args = sys.argv[sys.argv.index("--") + 1 :]
source, target_png = Path(args[0]), Path(args[1]).resolve()
view = args[2] if len(args) > 2 else "front"
grey = "grey" in args[3:]
scene = bpy.context.scene

rig = next(o for o in scene.objects if o.type == "ARMATURE")
rig.parent = None
rig.animation_data_clear()
keep = {rig, *rig.children_recursive}
for obj in list(scene.objects):
    if obj not in keep:
        bpy.data.objects.remove(obj)


def plain(name, colour):
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    shader = material.node_tree.nodes["Principled BSDF"]
    shader.inputs["Base Color"].default_value = (*colour, 1)
    shader.inputs["Roughness"].default_value = 0.95
    return material


paint = plain("Paint", (1, 1, 1))
attribute = paint.node_tree.nodes.new("ShaderNodeVertexColor")
attribute.layer_name = "Paint"
paint.node_tree.links.new(attribute.outputs[0], paint.node_tree.nodes["Principled BSDF"].inputs["Base Color"])

groups, at = {}, (0, 0, 0)
for line in source.read_text().splitlines():
    kind, *numbers = line.split()
    numbers = [float(n) for n in numbers]
    if kind == "at":
        at = numbers
    else:
        groups.setdefault(kind, []).append(numbers)
for name, points in groups.items():
    # Unreal mirrors Blender's Y axis.
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata([(p[0] / 100, -p[1] / 100, p[2] / 100) for p in points], [], [(i, i + 1, i + 2) for i in range(0, len(points), 3)])
    layer = mesh.color_attributes.new(name="Paint", type="BYTE_COLOR", domain="CORNER")
    for corner, p in zip(layer.data, points):
        corner.color_srgb = (p[3] / 255, p[4] / 255, p[5] / 255, 1)
    mesh.materials.append(paint)
    scene.collection.objects.link(bpy.data.objects.new(name, mesh))
    print(f"{name}: {len(points) // 3} triangles")

bpy.ops.mesh.primitive_plane_add(size=400, location=(20, 3.5, 0))
bpy.context.object.data.materials.append(plain("Meadow", (0.12, 0.26, 0.05)))

sun = bpy.data.lights.new("Sun", "SUN")
sun.energy, sun.angle, sun.color = 4, 0.05, (1, 0.82, 0.6)
lamp = bpy.data.objects.new("Sun", sun)
lamp.rotation_euler = (math.radians(50), 0, math.radians(-35))
scene.collection.objects.link(lamp)
world = scene.world or bpy.data.worlds.new("World")
scene.world = world
world.use_nodes = True
background = next(n for n in world.node_tree.nodes if n.type == "BACKGROUND")
background.inputs[0].default_value = (0.35, 0.55, 0.85, 1)
background.inputs[1].default_value = 0.9

man = Vector((at[0] / 100, -at[1] / 100, 0))
yaw = -math.radians(at[2])
ahead, right = Vector((math.cos(yaw), math.sin(yaw), 0)), Vector((math.sin(yaw), -math.cos(yaw), 0))
up = Vector((0, 0, 1))
# Naqeeb faces -Y at rest. He stands 3 m to George's left, side on.
horse = man - right * 3 + ahead * 0.5
fov = 55 if view == "front" else 40
if view == "side":
    eye, look = man + right * 5 + up * 1.3, man + up * 0.95
elif view == "back":
    eye, look = man - ahead * 5 + right * 1.5 + up * 1.8, man + up * 0.95
elif view == "face":
    eye, look, fov = man + ahead * 2.2 + right * 1 + up * 1.8, man + up * 1.5, 35
elif view == "play":
    # A 5.7 m boom, 16 degrees down, behind a horse 8 m to the west of him.
    horse = man + Vector((-8, 0, 0))
    pivot = horse + up * 1.26
    eye, look, fov = pivot + Vector((-5.4, 1.2, 1.6)), pivot + Vector((3, 0, 0)), 90
elif view == "yard":
    horse = Vector((11, 4, 0))
    eye, look, fov = Vector((7, 5, 4.5)), Vector((21, 3.5, 0.5)), 75
elif view == "top":
    eye, look, fov = Vector((20.5, 3.5, 24)), Vector((20.501, 3.5, 0)), 50
else:
    eye, look = man + ahead * 5 + right * 1.2 + up * 1.6, man + up * 0.95
rig.matrix_world = Matrix.Translation(horse) @ Matrix.Rotation(yaw + math.pi / 2 if view not in ("play", "yard") else math.pi / 2, 4, "Z")

camera = bpy.data.objects.new("Camera", bpy.data.cameras.new("Camera"))
scene.collection.objects.link(camera)
scene.camera = camera
camera.location = eye
camera.rotation_euler = (look - eye).to_track_quat("-Z", "Y").to_euler()
camera.data.angle = math.radians(fov)

scene.render.engine = "CYCLES"
scene.cycles.device = "CPU"
scene.cycles.samples = 16
scene.cycles.use_denoising = False
scene.render.threads_mode, scene.render.threads = "FIXED", 4
scene.view_settings.view_transform = "Standard"
scene.view_settings.look = "None"
scene.view_settings.use_curve_mapping = False
if grey:
    for material in bpy.data.materials:
        if material.use_nodes:
            for node in material.node_tree.nodes:
                if node.type == "BSDF_PRINCIPLED":
                    for link in list(node.inputs["Base Color"].links):
                        value = material.node_tree.nodes.new("ShaderNodeRGBToBW")
                        material.node_tree.links.new(link.from_socket, value.inputs[0])
                        material.node_tree.links.new(value.outputs[0], node.inputs["Base Color"])
scene.render.resolution_x, scene.render.resolution_y, scene.render.resolution_percentage = 800, 500, 100
scene.render.image_settings.file_format = "PNG"
scene.render.filepath = str(target_png)
bpy.ops.render.render(write_still=True)
