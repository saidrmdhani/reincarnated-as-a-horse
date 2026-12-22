"""Check the bay at rest and between animation frames, then run the wardrobe clearance test.

Run on Art/RideNaqeeb/Naqeeb-Bay.blend after Tools/HorseStyles/build.sh.
This check appends the outfits in memory. Export the clean source in a separate process.
"""
import math
import runpy
from pathlib import Path

import bmesh
import bpy
from mathutils.bvhtree import BVHTree

root = Path(__file__).resolve().parents[2]
scene = bpy.context.scene
rig = scene.objects["NAQEEB • Pose controls"]
body = scene.objects["Naqeeb • warmblood"]
bones = {bone.name for bone in rig.data.bones}
assert len(bones) == 44

materials = set()
triangles = 0
for obj in rig.children:
    if obj.type != "MESH":
        continue
    mesh = obj.data
    triangles += len(mesh.loop_triangles)
    assert mesh.color_attributes.active_color.name == "Pigment", obj.name
    assert mesh.uv_layers.active, obj.name
    modifier, = obj.modifiers
    assert modifier.type == "ARMATURE" and modifier.object == rig
    assert not modifier.use_deform_preserve_volume, "Preview must match linear skinning"
    for vertex in mesh.vertices:
        assert 1 <= len(vertex.groups) <= 4, (obj.name, vertex.index)
        assert all(obj.vertex_groups[g.group].name in bones for g in vertex.groups)
        assert math.isclose(sum(g.weight for g in vertex.groups), 1, abs_tol=1e-5)
    for face in mesh.polygons:
        materials.add(mesh.materials[face.material_index].name)
    surface = bmesh.new()
    surface.from_mesh(mesh)
    assert all(edge.is_manifold for edge in surface.edges), obj.name
    assert all(face.calc_area() > 1e-9 for face in surface.faces), obj.name
    surface.free()
assert materials == {"Copper bay", "Espresso", "Ivory", "Slate", "Velvet", "Obsidian"}
print("Bay", triangles, "triangles,", len(materials), "paint slots")

# A seam between the coat and muzzle must have the same paint on both sides.
head = scene.objects["Head • blaze"].data
mask = head.attributes["MuzzleWeight"]
assert mask.domain == "POINT"
assert any(0.1 < entry.value < 0.9 for entry in mask.data)
paint = head.color_attributes["Pigment"].data
seam = {}
for face in head.polygons:
    slot = head.materials[face.material_index].name
    if slot in ("Copper bay", "Velvet"):
        for i in face.loop_indices:
            seam.setdefault(head.loops[i].vertex_index, {})[slot] = paint[i].color[:3]
edges = [values for values in seam.values() if len(values) == 2]
assert edges and all(math.dist(values["Copper bay"], values["Velvet"]) < 0.001 for values in edges)

# One continuous body includes all four hooves. Ignore adjacent faces that share a vertex.
# The individual hair locks intentionally overlap each other and the neck.
faces = [tuple(t.vertices) for t in body.data.loop_triangles]
vertices = [set(t) for t in faces]


def check_body():
    posed = body.evaluated_get(bpy.context.evaluated_depsgraph_get())
    tree = BVHTree.FromPolygons([v.co for v in posed.data.vertices], faces, all_triangles=True)
    for a, b in tree.overlap(tree):
        if a < b and vertices[a].isdisjoint(vertices[b]):
            raise AssertionError(f"Body faces {a} and {b} cross at frame {scene.frame_current_final}")


rig.data.pose_position = "REST"
scene.frame_set(1)
check_body()
rig.data.pose_position = "POSE"
for strip in rig.animation_data.nla_tracks[0].strips:
    for frame in range(round(strip.frame_start), round(strip.frame_end)):
        for step in range(4):
            scene.frame_set(frame, subframe=step / 4)
            check_body()
    print(strip.name, "body clear at 120 Hz")

scene.frame_set(1)
with bpy.data.libraries.load(str(root / "build/horse-styles/Naqeeb-Styles.blend")) as (_, outfits):
    outfits.collections = ["Horse styles • optional"]
wardrobe, = outfits.collections
scene.collection.children.link(wardrobe)
assert len(wardrobe.objects) == 12
for piece in wardrobe.objects:
    piece.parent = rig
    piece.modifiers[0].object = rig

# Use the same pass-through rules as the original horse.
runpy.run_path(str(root / "Tools/HorseStyles/check.py"))
