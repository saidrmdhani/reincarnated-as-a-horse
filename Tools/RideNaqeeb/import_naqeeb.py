"""Import the rig and five in-place clips with Unreal's FBX factory."""
from pathlib import Path
import unreal as u

src = Path(__file__).resolve().parents[2] / "build/naqeeb"
dest = "/Game/Features/RideNaqeeb"
tools = u.AssetToolsHelpers.get_asset_tools()
mesh_only = "-NaqeebMeshOnly" in u.SystemLibrary.get_command_line().split()
clips = ("Walk", "Trot", "Canter", "Gallop", "Jump")
skeleton = u.load_asset(dest + "/Naqeeb_Skeleton")
assert skeleton


def pigment():
    """One lit shader for the bay. The office can still replace each slot independently."""
    path = dest + "/BayPigment"
    edit = u.MaterialEditingLibrary
    if u.EditorAssetLibrary.does_asset_exist(path):
        return u.load_asset(path)
    mat = tools.create_asset("BayPigment", dest, u.Material, u.MaterialFactoryNew())
    properties = u.MaterialProperty
    vertex = edit.create_material_expression(mat, u.MaterialExpressionVertexColor, -1050, 0)
    dyed = edit.create_material_expression(mat, u.MaterialExpressionLinearInterpolate, -710, -260)
    for name, pin, y in (("CoatColor", "A", -430), ("MuzzleColor", "B", -240)):
        param = edit.create_material_expression(mat, u.MaterialExpressionVectorParameter, -1050, y)
        param.set_editor_property("parameter_name", name)
        assert edit.connect_material_expressions(param, "", dyed, pin)
    assert edit.connect_material_expressions(vertex, "A", dyed, "Alpha")
    use_tint = edit.create_material_expression(mat, u.MaterialExpressionScalarParameter, -710, 140)
    use_tint.set_editor_property("parameter_name", "UseCoat")
    color = edit.create_material_expression(mat, u.MaterialExpressionLinearInterpolate, -420, -100)
    for source, pin in ((vertex, "A"), (dyed, "B"), (use_tint, "Alpha")):
        assert edit.connect_material_expressions(source, "", color, pin)
    assert edit.connect_material_property(color, "", properties.MP_BASE_COLOR)
    # Preserve the copper in shadow underneath the pine canopy.
    fill = edit.create_material_expression(mat, u.MaterialExpressionMultiply, -170, 60)
    fill.set_editor_property("const_b", 0.18)
    assert edit.connect_material_expressions(color, "", fill, "A")
    assert edit.connect_material_property(fill, "", properties.MP_EMISSIVE_COLOR)
    for prop, value, y in ((properties.MP_ROUGHNESS, 0.81, 180), (properties.MP_SPECULAR, 0.28, 290)):
        node = edit.create_material_expression(mat, u.MaterialExpressionConstant, -400, y)
        node.set_editor_property("r", value)
        assert edit.connect_material_property(node, "", prop)
    mat.set_editor_property("used_with_skeletal_mesh", True)
    edit.recompile_material(mat)
    assert u.EditorAssetLibrary.save_loaded_asset(mat, only_if_is_dirty=False)
    return mat


for name in (("Naqeeb",) if mesh_only else ("Naqeeb", *clips)):
    mesh = name == "Naqeeb"
    task = u.AssetImportTask()
    task.filename = str(src / (name + ".fbx"))
    task.destination_path = dest
    task.destination_name = "NaqeebBay" if mesh else name
    task.automated = True
    task.replace_existing = True
    task.save = True
    task.factory = u.FbxFactory()
    ui = u.FbxImportUI()
    ui.automated_import_should_detect_type = False
    ui.mesh_type_to_import = (u.FBXImportType.FBXIT_SKELETAL_MESH if mesh
                              else u.FBXImportType.FBXIT_ANIMATION)
    ui.import_as_skeletal = True
    ui.import_mesh = mesh
    ui.import_animations = not mesh
    ui.import_materials = False
    ui.import_textures = False
    ui.create_physics_asset = False
    ui.skeleton = skeleton
    if mesh:
        ui.skeletal_mesh_import_data.vertex_color_import_option = u.VertexColorImportOption.REPLACE
        ui.skeletal_mesh_import_data.normal_import_method = u.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS
    task.options = ui
    tools.import_asset_tasks([task])
    u.log("NAQEEB " + str(task.imported_object_paths))
    assert task.imported_object_paths and u.load_asset(dest + "/" + task.destination_name)
    if mesh:
        asset = u.load_asset(dest + "/NaqeebBay")
        assert asset.skeleton == skeleton
        # Unreal returns copies of the slot structs when iterating its array.
        slots = list(asset.get_editor_property("materials"))
        names = {str(slot.material_slot_name) for slot in slots}
        expected = {"Copper_bay", "Espresso", "Ivory", "Slate", "Velvet", "Obsidian"}
        assert len(slots) == len(expected) and names == expected, names
        paint = pigment()
        for slot in slots:
            slot.set_editor_property("material_interface", paint)
        asset.set_editor_property("materials", slots)
        assert all(slot.material_interface == paint for slot in asset.materials)
        assert u.EditorAssetLibrary.save_loaded_asset(asset, only_if_is_dirty=False)
        # New bones merge into the skeleton the clips and the Classic share.
        assert u.EditorAssetLibrary.save_loaded_asset(skeleton, only_if_is_dirty=False)
