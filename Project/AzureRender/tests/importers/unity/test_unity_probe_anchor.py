"""Explicit probe origins stay local to each rig and to its own material slots."""
from pathlib import Path
import sys
from types import SimpleNamespace
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))
from unity_skin import Palette


class ProbeAnchorTests(unittest.TestCase):
    def model(self, anchor=81, usage=1):
        toon = {"schemaVersion": 2, "class": "generic", "stylizedToon": {"schemaVersion": 1}}
        materials = [{"extras": {"azureRenderMaterial": toon}}, {"extras": {}},
                     {"extras": {"azureRenderMaterial": toon, "azureLightmap": {"schemaVersion": 1}}}]
        mesh = {"primitives": [{"material": i} for i in (0, 0, 1, 2)]}
        model = SimpleNamespace(data={"nodes": [{}, {}], "meshes": [mesh], "materials": materials})
        palette = Palette(model, {"81": 0, "9": 1})
        renderer = SimpleNamespace(data={"m_ProbeAnchor": {"fileID": anchor}, "m_LightProbeUsage": usage})
        palette.attach("9", renderer, None, 0, [])
        return [m["extras"].get("azureProbeAnchor") for m in materials]

    def test_local_node_zero_and_repeated_slots(self):
        self.assertEqual(self.model(), [0, None, None])
        self.assertEqual(self.model(anchor=9), [1, None, None])

    def test_absent_non_local_or_disabled_anchor_keeps_spatial_sampling(self):
        for anchor, usage in ((0, 1), (999, 1), (81, 0), (81, 2)):
            self.assertEqual(self.model(anchor, usage), [None] * 3)
