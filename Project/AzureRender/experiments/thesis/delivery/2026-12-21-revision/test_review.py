"""反例只在内存中构造，原稿和原始测量均只读。"""
import json
import unittest
from copy import deepcopy
from unittest.mock import patch
from zipfile import ZipFile

import pymupdf

import review


class RevisionTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = review.HERE
        docx = folder / (review.STEM + ".docx")
        cls.tables, cls.abstract = review.published()
        cls.text = None
        if docx.exists() or docx.with_suffix(".pdf").exists():
            with ZipFile(docx) as doc, pymupdf.open(docx.with_suffix(".pdf")) as pdf:
                tables, cls.text, abstract, info = review.check_pdf(doc, pdf, review.BASE / docx.name)
            review.check(info["navigationLinks"] == 102, "navigation")
            review.check(all(tables[k] == v for k, v in cls.tables.items()), "published table mismatch")
            review.expect(abstract, *review.read(folder/"review-data.json")["abstractMetrics"])
        with review.prior.public_archive() as z:
            cls.blocks = review.prior.inputs(z)
            cls.images = {r["block"]: r["imageSha256"] for r in
                          json.loads(z.read("frozen/formal-index.json"))["accepted"]}

    def test_completed_comparisons(self):
        self.assertEqual(len(self.blocks), 30)
        self.assertEqual(len(self.tables), 17)
        review.check_sphere(self.tables, self.text, self.abstract, self.blocks, self.images)
        review.editor_tables(self.tables, self.text, self.abstract, review.RUN)

    def test_sphere_pairing(self):
        for n, i, j, value in [("4.11",1,6,"−0.20"), ("4.12",2,2,"−16.29"),
                                ("4.12",3,1,"20"), ("4.12",3,4,"−0.38")]:
            with self.subTest(table=n, row=i, col=j):
                tables = deepcopy(self.tables)
                tables[n][i][j] = value
                with self.assertRaisesRegex(ValueError, n.replace(".", r"\.")):
                    review.check_sphere(tables, self.text, self.abstract, self.blocks, self.images)

    def test_retained_frame_checks(self):
        with review.prior.public_archive() as z:
            original = review.original_pairs(z, self.blocks)
        phone = review.mobile_pairs()
        records = review.rows(review.DATA/"2026-12-20-review/pairs.csv")
        for device in ("pixel6", "pixel7", "rtx4060"):
            for field in ("width", "height", "mesh", "order", "comparison", "numeratorFirst",
                          "gpuMs", "gpuPercent", "firstPercent", "lastPercent", "signReversed",
                          "cpuUs", "lowerVariance", "lowerCv"):
                with self.subTest(device=device, field=field):
                    rows = deepcopy(records)
                    row = next(item for item in rows if item["device"] == device)
                    old = row[field]
                    if old in ("True", "False"):
                        row[field] = str(old != "True")
                    elif field in ("comparison", "mesh", "order"):
                        row[field] = old[::-1]
                    else:
                        row[field] = str(float(old) + .0001)
                    with self.assertRaises(ValueError):
                        review.check_pairs(rows, original, phone)
        with self.assertRaises(ValueError):
            review.check_pairs([*records[1:], records[1]], original, phone)

    def test_unrounded_statistics(self):
        with review.prior.public_archive() as z:
            original = review.original_pairs(z, self.blocks)
        values = review.check_pairs(review.rows(review.DATA/"2026-12-20-review/pairs.csv"),
                                    original, review.mobile_pairs())
        self.assertEqual(values["pixel7"]["D/T"]["gpuMs"], "+0.571")
        self.assertEqual(values["pixel6"]["coarse1080GapMs"], "0.018")
        self.assertEqual([values[dev]["drift"] for dev in ("pixel6", "pixel7", "rtx4060")],
                         [13, 31, 3])
        for dev, lower, cv, flips in [("pixel6", [14,14], [12,12], 4),
                                      ("pixel7", [10,9], [10,9], 9),
                                      ("rtx4060", [7,11], [7,11], 3)]:
            self.assertEqual([values[dev][k]["variance"] for k in ("S/T", "D/T")], lower)
            self.assertEqual([values[dev][k]["cv"] for k in ("S/T", "D/T")], cv)
            self.assertEqual(values[dev]["D/S"]["flips"], flips)

    def test_whole_frame_direction(self):
        read_rows = review.rows

        def perturb(path):
            records = read_rows(path)
            if path.name == "contrasts.csv":
                # 将最大的正差改成接近零的负差，保持中间两项不变。
                items = [row for row in records if row["contrast"] == "D/S"]
                positive = max(items, key=lambda row: float(row["frameGpu_delta"]))
                positive["frameGpu_delta"] = "-0.000001"
            return records

        with patch.object(review, "rows", side_effect=perturb):
            with self.assertRaisesRegex(ValueError, "whole-frame direction"):
                review.editor_tables(self.tables, self.text, self.abstract, review.RUN)

    def test_image_pairing(self):
        images = self.images.copy()
        num = next(b.number for b in self.blocks if b.device == "pixel6")
        images[num] = None
        with self.assertRaisesRegex(ValueError, "image mismatch"):
            review.check_sphere(self.tables, self.text, self.abstract, self.blocks, images)

    def test_character_scope(self):
        for n, i, j, value in [("3.4",2,2,"528"), ("4.13",1,4,"105,954"),
                                ("4.14",3,2,"−0.0079"), ("4.14",6,3,"5/12"),
                                ("4.14",0,5,"CPU (ms)"), ("4.15",3,3,"10.39")]:
            with self.subTest(table=n, row=i, col=j):
                tables = deepcopy(self.tables)
                tables[n][i][j] = value
                with self.assertRaises(ValueError):
                    review.editor_tables(tables, self.text, self.abstract, review.RUN)

    def test_abstract_direction(self):
        altered = self.abstract.replace("+16.29%", "−16.29%")
        with self.assertRaisesRegex(ValueError, "16.29%"):
            review.check_sphere(self.tables, self.text, altered, self.blocks, self.images)

    def test_public_archive_digest(self):
        with patch.object(review.prior, "PUBLIC_SHA256", "0" * 64):
            with self.assertRaisesRegex(ValueError, "public measurements changed"):
                review.prior.public_archive()

    def test_published_table_inventory(self):
        data = review.read(review.HERE/"review-data.json")
        del data["tables"]["4.15"]
        with patch.object(review, "read", return_value=data):
            with self.assertRaisesRegex(ValueError, "public tables"):
                review.published()


if __name__ == "__main__":
    unittest.main()
