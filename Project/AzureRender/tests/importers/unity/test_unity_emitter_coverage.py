from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from catalog_evidence import emitter_coverage


class EmitterCoverage(unittest.TestCase):
    def setUp(self):
        self.windows = {"Sky": {"renderers": [dict(emitter="1", enabled=True)]},
                        "Events": {"renderers": [dict(emitter=k, enabled=True) for k in ("2", "3")]}}
        self.entries = [dict(name="Sky", activeNodes=[]),
                        dict(name="Events", activeNodes=["particle-2-0", "particle-3-1"])]
        self.nodes = {k: dict(id=k, resourceId="m", components={"azure.particle-emitter": {"data": {}}})
                      for k in self.entries[1]["activeNodes"]}
        self.nodes["particle-3-1"]["components"]["azure.particle-emitter"]["data"]["birthSource"] = "particle-2-0"

    def verify(self):
        return emitter_coverage(self.windows, {"Sky"}, self.entries, self.nodes, lambda rid: 5)

    def test_distinct_sources_and_models_per_view(self):
        self.assertEqual(self.verify(), {"Events": {"emitters": 2, "pools": 2, "slots": 10}})
        self.entries[1]["activeNodes"].append("particle-3-1")
        with self.assertRaises(ValueError):
            self.verify()

    def test_empty_parent_requires_both_constant_rates_and_no_bursts(self):
        rate = dict(minMaxState="0", scalar="0")
        module = dict(rateOverTime=rate, rateOverDistance=dict(rate), m_BurstCount="0", m_Bursts=[])
        self.windows["Events"]["renderers"].append(dict(
            emitter="4", enabled=True, particle=dict(modules={"EmissionModule": module})))
        self.assertEqual(self.verify()["Events"]["zeroEmission"], ["4"])
        module["rateOverDistance"]["scalar"] = "1"
        with self.assertRaises(ValueError):
            self.verify()
        module["rateOverDistance"]["scalar"] = "0"
        module["m_Bursts"] = [{"time": 2}]
        with self.assertRaises(ValueError):
            self.verify()

    def test_omitted_pool_and_cross_view_birth_are_failures(self):
        self.entries[1]["activeNodes"].pop()
        with self.assertRaises(ValueError):
            self.verify()
        self.setUp()
        props = self.nodes["particle-3-1"]["components"]["azure.particle-emitter"]["data"]
        props["birthSource"] = "external"
        with self.assertRaises(ValueError):
            self.verify()
