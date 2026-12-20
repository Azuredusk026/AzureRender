"""发布版缺项、错误归档与路径失配。"""
from copy import deepcopy
import unittest

from evidence import HERE, read, unpack
from live_review import verified_trace, verify_checks, verify_visuals, verify_log
from validation_deltas import assess

BASE = HERE.parents[1]/"evidence/2026-12-20-npr-live"


class LiveReviewTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.identity = read(BASE/"review.json")["identity"]
        cls.visuals = unpack(BASE/"visuals.json.gz")
        cls.trace = unpack(BASE/"vulkan.json.gz")
        cls.earlier = unpack(BASE/"earlier.json.gz")

    def test_complete(self):
        verify_visuals(self.visuals,self.identity)
        verify_checks(read(BASE/"checks.json"))
        self.assertEqual(verified_trace(self.trace,self.earlier), read(BASE/"review.json")["vulkan"])

    def test_original_mismatch_is_retained(self):
        data = unpack(BASE/"validation.json.gz")
        summary = assess(data,self.identity,self.visuals["matrix"])
        self.assertEqual(summary["valid"]["pathErrors"],[0,0,16,16])
        self.assertEqual(summary["valid"]["perShotMaxOutside"],0)
        self.assertTrue(all(not v["frames"] for k,v in summary.items() if k!="valid"))
        data["valid"]["frames"][30]["changed"] = 0
        with self.assertRaisesRegex(ValueError,"Pixel count"):
            assess(data,self.identity,self.visuals["matrix"])

    def test_incomplete_startup(self):
        events = self.visuals["startup"]["launch-live"]["events"]
        with self.assertRaisesRegex(ValueError,"Incomplete"):
            verify_log(events[:-1],6)

    def test_mixed_editor(self):
        version = dict(self.identity,editorSha256=self.earlier["run"]["editorSha256"])
        with self.assertRaisesRegex(ValueError,"Different editor"):
            verify_visuals(self.visuals,version)

    def test_missing_outline_case(self):
        bad = deepcopy(self.visuals)
        bad["matrix"]["cases"].pop()
        with self.assertRaisesRegex(ValueError,"View selection"):
            verify_visuals(bad,self.identity)

    def test_one_material_pixel(self):
        bad = deepcopy(self.visuals)
        bad["native"]["comparison"][1]["mismatchedPixels"] = 1
        with self.assertRaisesRegex(ValueError,"Native"):
            verify_visuals(bad,self.identity)

    def test_validation_warning(self):
        bad = deepcopy(self.visuals)
        bad["validation"]["validClock"]["warnings"] = 1
        with self.assertRaisesRegex(ValueError,"Sync"):
            verify_visuals(bad,self.identity)

    def test_bad_attachment_index(self):
        bad = deepcopy(self.trace)
        bad["replay"]["traces"][2]["stages"][0]["indices"][0] = 1
        with self.assertRaisesRegex(ValueError,"mapping"):
            verified_trace(bad,self.earlier)

    def test_changed_post_image(self):
        bad = deepcopy(self.trace)
        bad["replay"]["traces"][1]["stages"][2]["pixelsSha256"] = "a"*64
        with self.assertRaisesRegex(ValueError,"diverge"):
            verified_trace(bad,self.earlier)

    def test_old_shaders(self):
        bad = read(BASE/"checks.json")
        bad["catalog"]["byteExactPrograms"] = 572
        with self.assertRaisesRegex(ValueError,"SPIR-V"):
            verify_checks(bad)


if __name__=="__main__":
    unittest.main()
