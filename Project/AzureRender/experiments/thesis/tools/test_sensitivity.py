"""Regression checks on archive pairing and the two figures, including their denominators."""
import csv
import io
import unittest
import xml.etree.ElementTree as ET

import paired_sensitivity as study


class SensitivityTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.root = study.HERE/"evidence/2026-12-20-review"
        cls.report = study.audit(study.ARCHIVE,study.PHONE)
        cls.stats, cls.raw = study.results(cls.report)

    def test_export_matches_archive(self):
        saved = study.read(self.root/"sensitivity.json")
        mobile, series = study.mobile_conditions(self.report)
        self.assertEqual(saved["conditions"],mobile)
        self.assertEqual(saved["indexSha256"],self.report["indexSha256"])
        self.assertEqual(saved["summaries"],self.stats)
        self.assertEqual(study.read(self.root/"pixel7-every50.json"),{str(k):v for k,v in series.items()})
        buffer = io.StringIO()
        writer = csv.DictWriter(buffer, self.raw[0].keys(),lineterminator="\n")
        writer.writeheader()
        writer.writerows(self.raw)
        self.assertEqual(buffer.getvalue(),(self.root/"pairs.csv").read_text(encoding="utf8"))

    def test_matched_series_is_descriptive_only(self):
        self.assertEqual(len({(r["device"],r["block"],r["comparison"]) for r in self.raw}),150)
        self.assertEqual(self.stats["pixel7Matched"]["full"]["S/T"]["n"],14)
        self.assertEqual(self.stats["pixel7"]["full"]["S/T"]["n"],20)
        self.assertAlmostEqual(self.stats["pixel7"]["full"]["S/T"]["medianPercent"],16.293,3)
        self.assertEqual(self.stats["pixel7"]["full"]["D/S"]["signReversed"],9)
        self.assertLess(self.stats["pixel7"]["full"]["D/S"]["medianPercent"],0)
        self.assertGreater(self.stats["pixel7Matched"]["full"]["D/S"]["medianPercent"],0)

    def test_all_accepted_conditions_and_all_paths(self):
        def elements(name, element):
            return ET.parse(self.root/(name+".svg")).findall(".//{http://www.w3.org/2000/svg}"+element)
        self.assertEqual(len(elements("condition-medians","circle")),36)
        lines = elements("pixel7-series","polyline")
        self.assertEqual(len(lines),60)
        self.assertTrue(all(len(line.get("points").split())==20 for line in lines))

    def test_invalid_timing_and_incomplete_group(self):
        for invalid in (0,-1,float("inf"),float("nan")):
            with self.assertRaises(ValueError):
                study.delta(invalid,1)
            with self.assertRaises(ValueError):
                study.delta(1,invalid)
        with self.assertRaises(ValueError):
            study.describe_pairs(self.raw[:2])


if __name__=="__main__":
    unittest.main()
