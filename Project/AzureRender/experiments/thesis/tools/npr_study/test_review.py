"""Replay actual receipts and ensure a damaged measurement cannot pass the audit."""
from copy import deepcopy
from pathlib import Path
import sys
import unittest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from audit import audit_trace, presentation, timing_summary
from evidence import unpack, verify, verify_trace

ARCHIVE = HERE.parents[1]/"evidence/2026-12-20-npr-editor"


class Receipts(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.vulkan = unpack(ARCHIVE/"vulkan.json.gz")
        cls.screen = unpack(ARCHIVE/"screen.json.gz")["data"]

    def test_pack(self):
        self.assertEqual(len(verify(ARCHIVE)["timing"]), 6)

    def bad_replay(self, mutation):
        record = deepcopy(self.vulkan)
        mutation(record["replay"]["traces"])
        with self.assertRaises(ValueError):
            verify_trace(record)

    def bad_time(self, mutation):
        data = deepcopy(self.screen)
        mutation(data)
        with self.assertRaises(ValueError):
            timing_summary(**data)

    def test_missing_prepass(self):
        self.bad_replay(lambda t: t[1]["beforeMaterials"].pop(0))

    def test_incorrect_material_shader(self):
        def change(traces):
            traces[1]["materials"][2]["fragmentSha256"] = traces[1]["materials"][-1]["fragmentSha256"]
        self.bad_replay(change)

    def test_wrong_subpass(self):
        self.bad_replay(lambda t: t[1]["stages"][0].update(attachments=[0,1]))

    def test_dynamic_barrier_absent(self):
        self.bad_replay(lambda t: t[2].update(barriers=[]))

    def test_wrong_render_extent(self):
        self.bad_replay(lambda t: t[2]["stages"][0].update(textureExtent=[0,0]))

    def test_divergent_post_process(self):
        def change(traces):
            traces[0]["stages"][1]["pixelsSha256"] = traces[0]["stages"][2]["pixelsSha256"]
        self.bad_replay(change)

    def test_same_rdc_repeated(self):
        traces = deepcopy(self.vulkan["replay"])
        traces["traces"][1] = traces["traces"][0]
        with self.assertRaises(ValueError):
            audit_trace(traces)

    def test_path_from_incorrect_slot(self):
        self.bad_time(lambda data: data["live"]["retired"][540].update(path=0))

    def test_missing_frame(self):
        self.bad_time(lambda data: data["rows"].pop(40))

    def test_stale_csv_path(self):
        self.bad_time(lambda data: data["rows"][540].update(renderPath="traditional"))

    def test_capture_contamination(self):
        self.bad_time(lambda data: data["run"]["command"].append("--fixed-frame-step"))

    def test_no_fake_interpolation(self):
        stream = self.screen["report"]["presentTiming"]
        receipt = presentation(stream, len(self.screen["rows"]), [])
        self.assertFalse(receipt["uninterrupted"])
        self.assertGreater(len(receipt["unavailable"]), 0)
        self.assertGreater(receipt["observed"]["count"], receipt["adjacent"]["count"])
        self.assertEqual(receipt["observed"]["count"], stream["complete"]-len(receipt["unavailable"])-1)

    def test_domain_reset_separates_samples(self):
        stream = deepcopy(self.screen["report"]["presentTiming"])
        stream["series"][-1]["generation"] += 1
        result = presentation(stream, len(self.screen["rows"]), [])
        self.assertIn(stream["series"][-1]["frame"], result["changedDomain"])

    def test_duplicate_presentation_id(self):
        self.bad_time(lambda data: data["report"]["presentTiming"]["series"][5].update(frame=1))

    def test_probe_data_distinct(self):
        for name in ("probe", "probeClock"):
            item = unpack(ARCHIVE/(name+".json.gz"))
            self.assertEqual(item["wakeups"]["count"], item["diagnostic"]["samples"])
            self.assertEqual([s["frame"] for s in item["diagnostic"]["stalls"]],
                             [s["frame"] for s in item["summary"]["over33ms"]])


if __name__ == "__main__":
    unittest.main()
