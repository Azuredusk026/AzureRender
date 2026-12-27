"""Only the clamped fallback stream may disable a baked chart on a snapshot."""
import copy
from pathlib import Path
import sys
import unittest

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))
from unity_mesh import Model
from unity_lightmap_uv import repair_clamped_lightmap


class ClampedLightmapTests(unittest.TestCase):
    def fixture(self, component=5123, indices=(3, 4, 5)):
        model = Model()
        points = np.array([[-.1, 0], [1, 0], [0, 1], [-.1, .4], [-.2, .4], [.5, .8]])
        attrs = {"TEXCOORD_0": model.accessor(points, "VEC2"),
                 "TEXCOORD_1": model.accessor(np.clip(points, 0, 1), "VEC2")}
        prim = {"material": 0, "attributes": attrs}
        if indices is not None:
            prim["indices"] = model.accessor(indices, "SCALAR", component)
        model.data["meshes"] = [{"primitives": [prim]}]
        model.data["materials"] = [{"extras": {"azureLightmap": {"texture": 3}, "azureSlotId": "0"}}]
        return model.finish(), bytes(model.buffer)

    def test_collapsed_chart_withdraws_only_the_baked_binding(self):
        for component in (5123, 5125, None):
            model, data = self.fixture(component, (3, 4, 5) if component else None)
            expected = copy.deepcopy(model)
            fixed = repair_clamped_lightmap(model, data, "uv0-clamp")
            self.assertEqual(model, expected)
            del expected["materials"][0]["extras"]["azureLightmap"]
            self.assertEqual(fixed, expected)
            self.assertIsNone(repair_clamped_lightmap(fixed, data, "uv0-clamp"))

    def test_undrawn_points_authored_uv1_and_preexisting_degeneracy_are_preserved(self):
        for indices in ((0, 1, 2), (3, 3, 5)):
            model, data = self.fixture(indices=indices)
            self.assertIsNone(repair_clamped_lightmap(model, data, "uv0-clamp"))
        model, data = self.fixture()
        for stream in ("uv1", "batch-remap", "ambient-fallback", None):
            self.assertIsNone(repair_clamped_lightmap(model, data, stream))

    def test_unrelated_material_and_interleaved_view_are_not_reassigned(self):
        model, data = self.fixture()
        model["materials"].append(copy.deepcopy(model["materials"][0]))
        extra = copy.deepcopy(model["meshes"][0]["primitives"][0])
        extra["material"] = 1
        extra.pop("indices")
        extra["attributes"]["TEXCOORD_1"] = extra["attributes"]["TEXCOORD_0"]
        model["meshes"][0]["primitives"].append(extra)
        result = repair_clamped_lightmap(model, data, "uv0-clamp")
        self.assertNotIn("azureLightmap", result["materials"][0]["extras"])
        self.assertEqual(result["materials"][1], model["materials"][1])
        model["bufferViews"][0]["byteStride"] = 8
        with self.assertRaises(ValueError):
            repair_clamped_lightmap(model, data, "uv0-clamp")

    def test_negative_asset_indices_do_not_alias_the_last_entry(self):
        for field in ("indices", "material"):
            model, data = self.fixture()
            model["meshes"][0]["primitives"][0][field] = -1
            with self.assertRaises(ValueError):
                repair_clamped_lightmap(model, data, "uv0-clamp")

    def test_invalid_triangle_list_and_incomplete_accessors_are_rejected(self):
        for indices in ((0, 1), (0, 1, 6)):
            with self.assertRaises(ValueError):
                repair_clamped_lightmap(*self.fixture(indices=indices), "uv0-clamp")
        model, data = self.fixture()
        with self.assertRaises(ValueError):
            repair_clamped_lightmap(model, data[:-1], "uv0-clamp")
        model["bufferViews"][0]["byteLength"] -= 1
        with self.assertRaises(ValueError):
            repair_clamped_lightmap(model, data, "uv0-clamp")


if __name__ == "__main__":
    unittest.main()
