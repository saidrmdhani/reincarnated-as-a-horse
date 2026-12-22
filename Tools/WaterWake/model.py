"""A bead of water, in metres. Exports build/WaterWake/Bead.fbx.

blender -b --python-exit-code 1 -P Tools/WaterWake/model.py

The game stretches it along its path, so it is round here.
"""

from pathlib import Path

import bmesh
import bpy

out = Path(__file__).resolve().parents[2] / "build" / "WaterWake"
out.mkdir(parents=True, exist_ok=True)
bpy.ops.wm.read_factory_settings(use_empty=True)
mesh = bpy.data.meshes.new("Bead")
bm = bmesh.new()
bmesh.ops.create_icosphere(bm, subdivisions=2, radius=0.034)
bm.to_mesh(mesh)
bm.free()
mesh.shade_smooth()
bead = bpy.data.objects.new("Bead", mesh)
bpy.context.scene.collection.objects.link(bead)
bpy.ops.export_scene.fbx(filepath=str(out / "Bead.fbx"), object_types={"MESH"}, axis_forward="Y", axis_up="Z",
                         mesh_smooth_type="FACE", use_mesh_modifiers=True, bake_anim=False)
