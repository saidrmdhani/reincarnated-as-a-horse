"""Expose sampled downstream direction and vertex foam on the shared stream material."""

import unreal as u


def apply_stream_flow(material):
    edit = u.MaterialEditingLibrary
    nodes = [
        edit.get_material_property_input_node(material, prop)
        for prop in (u.MaterialProperty.MP_BASE_COLOR, u.MaterialProperty.MP_OPACITY,
                     u.MaterialProperty.MP_NORMAL)
    ]
    if all("RegionalFlow" in str(expr.get_editor_property("code")) for expr in nodes):
        return
    flow = edit.create_material_expression(material, u.MaterialExpressionVectorParameter, -1180, 1260)
    flow.set_editor_property("parameter_name", "RegionalFlow")
    flow.set_editor_property("default_value", u.LinearColor(0, 1, 0, 0))
    foam = edit.create_material_expression(material, u.MaterialExpressionVertexColor, -1180, 1400)
    for expr in nodes:
        code = str(expr.get_editor_property("code"))
        before = "float across = saturate(1 - abs(P.x + 400) / 300.0);"
        assert before in code
        code = code.replace(before, """float2 downstream = RegionalFlow.xy;
float2 crossStream = float2(downstream.y, -downstream.x);
float lateral = dot(P.xy, crossStream);
float along = dot(P.xy, downstream);
float across = lerp(saturate(1 - abs(P.x + 400) / 300.0), 0.65, RegionalFlow.z);""")
        code = code.replace("P.x * 0.024", "lateral * 0.024").replace("P.y - T * speed", "along - T * speed")
        code = code.replace("P.x * 0.06", "lateral * 0.06").replace("P.x * 0.045", "lateral * 0.045")
        before = "float foam = saturate("
        assert before in code
        code = code.replace(before, "edge = lerp(edge, MeshFoam, RegionalFlow.z);\n" + before)
        code = code.replace("float2 g = slope;", "float2 g = crossStream * slope.x + downstream * slope.y;")
        expr.set_editor_property("code", code)
        inputs = list(expr.get_editor_property("inputs"))
        for name in ("RegionalFlow", "MeshFoam"):
            pin = u.CustomInput()
            pin.set_editor_property("input_name", name)
            inputs.append(pin)
        expr.set_editor_property("inputs", inputs)
        assert edit.connect_material_expressions(flow, "RGB", expr, "RegionalFlow")
        assert edit.connect_material_expressions(foam, "A", expr, "MeshFoam")


if __name__ == "__main__":
    stream = u.EditorAssetLibrary.load_asset("/Game/Features/PineValley/Stream")
    apply_stream_flow(stream)
    assert u.EditorAssetLibrary.save_loaded_asset(stream, False)
