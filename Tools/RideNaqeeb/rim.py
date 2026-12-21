"""Create Naqeeb's rim light: an additive overlay of warm sun on the edges and cool sky on the back."""
import unreal as u

root = "/Game/Features/RideNaqeeb"
edit = u.MaterialEditingLibrary
if u.EditorAssetLibrary.does_asset_exist(root + "/Rim"):
    u.EditorAssetLibrary.delete_asset(root + "/Rim")
mat = u.AssetToolsHelpers.get_asset_tools().create_asset(
    "Rim", root, u.Material, u.MaterialFactoryNew()
)
mat.set_editor_property("blend_mode", u.BlendMode.BLEND_ADDITIVE)
mat.set_editor_property("shading_model", u.MaterialShadingModel.MSM_UNLIT)
mat.set_editor_property("used_with_skeletal_mesh", True)
code = edit.create_material_expression(mat, u.MaterialExpressionCustom, -350, 0)
pins = {
    "N": edit.create_material_expression(mat, u.MaterialExpressionVertexNormalWS, -700, -100),
    "V": edit.create_material_expression(mat, u.MaterialExpressionCameraVectorWS, -700, 0),
    "L": edit.create_material_expression(
        mat, u.MaterialExpressionSkyAtmosphereLightDirection, -700, 100
    ),
}
inputs = []
for key in pins:
    pin = u.CustomInput()
    pin.set_editor_property("input_name", key)
    inputs.append(pin)
code.set_editor_property("inputs", inputs)
code.set_editor_property(
    "code",
    """
float facing = 1 - saturate(dot(N, V));
float edge = pow(facing, 4.0);
// Riding into the sun, light spills around the mane, neck and legs.
float into = pow(saturate(dot(-V, L)), 3);
float sun = saturate(dot(N, L) * 0.6 + 0.4) + into * 1.5;
float day = saturate(L.z * 8.0 + 0.3);
float3 warm = float3(1.0, 0.70, 0.40) * edge * sun * 0.34 * day;
// Open sky lifts the crest, back and tail, so dark hair keeps its planes in the shade.
float3 cool = float3(0.34, 0.50, 0.80) * pow(facing, 2.0) * saturate(N.z * 0.7 + 0.3) * 0.045 * day;
return warm + cool;
""",
)
for key, src in pins.items():
    assert edit.connect_material_expressions(src, "", code, key)
assert edit.connect_material_property(code, "", u.MaterialProperty.MP_EMISSIVE_COLOR)
assert u.EditorAssetLibrary.save_loaded_asset(mat, False)
