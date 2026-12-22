"""反例只在内存中构造，原稿和原始测量均只读。"""
import json
import unittest
import xml.etree.ElementTree as ET
from copy import deepcopy
from pathlib import Path
from unittest.mock import patch
from zipfile import ZipFile

import pymupdf

import excerpt
import review


class ExcerptTests(unittest.TestCase):
    def manuscript(self, chapters=range(1, 7), keywords=True, before_refs=False):
        # 用可变的摘要和章节长度验证页首边界。页脚应排除在标题匹配范围外。
        doc = pymupdf.open()
        self.addCleanup(doc.close)
        pages = ["Front matter", "ABSTRACT\nExample", "Keywords: a" if keywords else "Example",
                 "TABLE OF CONTENTS\nCHAPTER 1 ...... 1", "CHAPTER 2 ...... 3"]
        for n in chapters:
            pages.append(f"CHAPTER {n}\nText {n}")
            if n == 1:
                pages.append("Continued")
        if before_refs:
            pages.append("APPENDIX A")
        pages += ["REFERENCES", "APPENDIX A", "Other material"]
        for n, text in enumerate(pages):
            page = doc.new_page()
            if n in (1, 2):
                page.insert_text((300, 793), "iv" if n == 1 else "v")
            elif text == "Continued":
                page.insert_text((300, 793), "2")
            page.insert_text((80, 85), text)
            doc.xref_set_key(page.xref, "Group", "<</Type/Group/S/Transparency/CS/DeviceRGB>>")
        return doc

    def test_word_footer_labels_survive_reflow(self):
        full = self.manuscript()
        self.assertFalse(full.get_page_labels())
        with pymupdf.open(stream=excerpt.extract(full), filetype="pdf") as sub:
            self.assertEqual([p.get_label() for p in sub], ["iv", "v", "1", "2", "3", "4", "5", "6", "7"])
            self.assertEqual(excerpt.verify(full, sub), 9)

    def test_wrong_label_with_unchanged_page_content(self):
        full = self.manuscript()
        raw = excerpt.extract(full)
        for front, body in [(3, 1), (4, 2)]:
            with self.subTest(front=front, body=body), pymupdf.open(stream=raw, filetype="pdf") as sub:
                sub.set_page_labels([{"startpage": 0, "style": "r", "firstpagenum": front},
                                     {"startpage": 2, "style": "D", "firstpagenum": body}])
                with self.assertRaisesRegex(ValueError, "页码标签"):
                    excerpt.verify(full, sub)

    def test_missing_or_misdirected_bookmarks(self):
        full = self.manuscript()
        with pymupdf.open(stream=excerpt.extract(full), filetype="pdf") as sub:
            toc = sub.get_toc()
            toc[1][2] = 2
            for replacement in (toc, []):
                sub.set_toc(replacement)
                with self.assertRaisesRegex(ValueError, "书签"):
                    excerpt.verify(full, sub)

    def test_printed_number_must_agree_with_navigation(self):
        full = self.manuscript()
        page = full[6]
        page.add_redact_annot(page.search_for("2")[0])
        page.apply_redactions()
        page.insert_text((300, 793), "3")
        with self.assertRaisesRegex(ValueError, "印刷页码"):
            excerpt.extract(full)

    def test_reflow_and_word_transparency(self):
        full = self.manuscript()
        with pymupdf.open(stream=excerpt.extract(full), filetype="pdf") as sub:
            self.assertEqual(excerpt.verify(full, sub), 9)
            self.assertEqual([item[2] for item in sub.get_toc()], [1, 3, 5, 6, 7, 8, 9])
            self.assertTrue(all("Front matter" not in p.get_text() for p in sub))
            sub.xref_set_key(sub[0].xref, "Group", "null")
            with self.assertRaisesRegex(ValueError, "透明度组"):
                excerpt.verify(full, sub)

    def test_ambiguous_or_incomplete_sections(self):
        for ordering in ((1, 2, 4, 5, 6), (1, 2, 2, 3, 4, 5, 6), (1, 3, 2, 4, 5, 6), range(1, 8)):
            with self.subTest(order=ordering), self.assertRaisesRegex(ValueError, "顺序异常"):
                excerpt.extract(self.manuscript(ordering))
        with self.assertRaisesRegex(ValueError, "关键词"):
            excerpt.extract(self.manuscript(keywords=False))
        with self.assertRaisesRegex(ValueError, "附录"):
            excerpt.extract(self.manuscript(before_refs=True))

    def test_wrong_page_extra_page_and_altered_text(self):
        full = self.manuscript()
        raw = excerpt.extract(full)
        for op in ("order", "extra", "edit"):
            with self.subTest(op=op), pymupdf.open(stream=raw, filetype="pdf") as sub:
                if op == "order":
                    sub.move_page(3, 2)
                elif op == "extra":
                    sub.new_page()
                else:
                    sub[1].insert_text((100, 350), "Changed")
                with self.assertRaisesRegex(ValueError, "内容流|页数"):
                    excerpt.verify(full, sub)

    def test_annotation_and_output_guard(self):
        doc = self.manuscript()
        page = doc[1]
        page.add_text_annot((100, 200), "Unreviewed")
        with self.assertRaisesRegex(ValueError, "交互内容"):
            excerpt.extract(doc)
        with patch.object(Path, "exists", return_value=True), self.assertRaises(FileExistsError):
            excerpt.run(Path("input.pdf"), output=Path("occupied.pdf"))


class LayoutTests(unittest.TestCase):
    def test_chapter_opening_and_centred_footer(self):
        with pymupdf.open() as doc:
            page = doc.new_page(width=595, height=842)
            page.insert_text((250, 90), "CHAPTER 1")
            review.check_footer(page, "", 319)
            with self.assertRaisesRegex(ValueError, "footer"):
                review.check_footer(page, "1", 319)
            page.insert_text((316, 785), "1", fontsize=11)
            review.check_footer(page, "1", 319)
            with self.assertRaisesRegex(ValueError, "footer"):
                review.check_footer(page, "", 319)
            with self.assertRaisesRegex(ValueError, "footer"):
                review.check_footer(page, "2", 319)

    def test_front_footer_alignment_and_duplicate(self):
        with pymupdf.open() as doc:
            page = doc.new_page(width=595, height=842)
            page.insert_text((515, 796), "xi", fontsize=11)
            review.check_footer(page, "xi")
            with self.assertRaisesRegex(ValueError, "footer position"):
                review.check_footer(page, "xi", 319)
            page.insert_text((315, 796), "xi", fontsize=11)
            with self.assertRaisesRegex(ValueError, "footer"):
                review.check_footer(page, "xi", 319)

    def test_chapter_sections(self):
        w = review.W
        body = ET.Element(w+"body")
        ET.SubElement(ET.SubElement(body, w+"p"), w+"t").text = "REFERENCES"
        ET.SubElement(body, w+"sectPr")
        for index in range(7):
            section = ET.SubElement(body, w+"sectPr")
            ET.SubElement(section, w+"pgSz", {w+"w": "11909"})
            ET.SubElement(section, w+"pgMar", {w+"left": "2268", w+"right": "1418"})
            if index < 2:
                ET.SubElement(section, w+"pgNumType", {w+"start": "1"})
            ET.SubElement(section, w+"titlePg")
        labels = [""] * 12 + [str(i) for i in range(1, 62)]
        starts = [1, 6, 13, 26, 46, 52]
        fields = [(f"chapter{i}", str(v)) for i, v in enumerate(starts, 1)]
        hidden, centres = review.section_layout(body, fields, labels)
        self.assertEqual(hidden, {0, 1, 12, 17, 24, 37, 57, 63})
        self.assertAlmostEqual(centres[-1], 318.975)
        with self.assertRaisesRegex(ValueError, "chapter order"):
            review.section_layout(body, fields[:-1]+[("chapter6", "46")], labels)
        restart = ET.SubElement(section, w+"pgNumType", {w+"start": "1"})
        with self.assertRaisesRegex(ValueError, "page restart"):
            review.section_layout(body, fields, labels)
        section.remove(restart)
        section.find(w+"titlePg").set(w+"val", "0")
        with self.assertRaisesRegex(ValueError, "different first page"):
            review.section_layout(body, fields, labels)
        section.remove(section.find(w+"titlePg"))
        with self.assertRaisesRegex(ValueError, "different first page"):
            review.section_layout(body, fields, labels)

    def test_schedule_appendix(self):
        expected = review.schedule_table()
        self.assertEqual(expected[1][2:], ["8.40×10⁻⁵", ".0029", ".0078", ".8398"])
        self.assertEqual(expected[-1][-1], ".0879")
        review.check_schedule_table(expected, expected)
        for row in range(1, 9):
            for col in range(2, 6):
                with self.subTest(row=row, col=col):
                    altered = deepcopy(expected)
                    altered[row][col] = ".0500"
                    with self.assertRaisesRegex(ValueError, "Table A.1"):
                        review.check_schedule_table(altered, expected)
        with self.assertRaisesRegex(ValueError, "row count"):
            review.check_schedule_table(expected[:-1], expected)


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

    def test_pause_and_retry_rule(self):
        with review.prior.public_archive() as z:
            plan = json.loads(z.read("frozen/formal-plan.json"))
            pause = json.loads(z.read("frozen/pause-checkpoint.json"))
        cache = review.read(review.HERE.parent/"2026-12-13-revised/cache_info.json")
        review.check_collection(plan, pause, cache)
        for field, value in [("reason", "thermal failure"), ("rejectedBlocks", 1),
                             ("completedBlocks", 40), ("pausedUtc", "2026-11-13T00:00:00Z")]:
            with self.subTest(field=field), self.assertRaisesRegex(ValueError, "pause record"):
                review.check_collection(plan, {**pause, field: value}, cache)
        plan["gates"]["retry"] = "Retry one failed path."
        with self.assertRaisesRegex(ValueError, "thermal retry rule"):
            review.check_collection(plan, pause, cache)

    def test_cache_identity_and_units(self):
        with review.prior.public_archive() as z:
            plan = json.loads(z.read("frozen/formal-plan.json"))
            pause = json.loads(z.read("frozen/pause-checkpoint.json"))
        cache = review.read(review.HERE.parent/"2026-12-13-revised/cache_info.json")
        for field, value, message in [
                ("name", "desktop", "device identity"),
                ("driverInventory", cache["name"] + ", 592.82", "cache provenance"),
                ("L2Bytes", 32000000, "L2 capacity"),
                ("MiB", cache["MiB"][:1], "uncompressed image sizes")]:
            with self.subTest(field=field), self.assertRaisesRegex(ValueError, message):
                review.check_collection(plan, pause, {**cache, field: value})
        cache["MiB"][0]["fiveImages"] = cache["MiB"][0]["threeImages"]
        with self.assertRaisesRegex(ValueError, "uncompressed image sizes"):
            review.check_collection(plan, pause, cache)

    def test_replay_coverage(self):
        table = self.tables["4.13"]
        report = review.read(review.DATA/"2026-12-20-npr-counters/summary.json")
        review.check_counter_table(table, report)
        for count in (0, 1, 2, 4):
            altered = {**report, "attempts": (report["attempts"] * 2)[:count]}
            with self.subTest(count=count), self.assertRaisesRegex(ValueError, "three replay rounds"):
                review.check_counter_table(table, altered)
        for n, attempt in enumerate(report["attempts"]):
            for path in attempt:
                altered = deepcopy(report)
                del altered["attempts"][n][path]
                with self.subTest(n=n, path=path), self.assertRaisesRegex(ValueError, "three replay paths"):
                    review.check_counter_table(table, altered)

    def test_counter_labels_and_missing_samples(self):
        table = deepcopy(self.tables["4.13"])
        report = review.read(review.DATA/"2026-12-20-npr-counters/summary.json")
        pair = report["attempts"][-1]["dynamic"]
        for samples in ({}, {"dram__bytes_read.sum": 0},
                        {"dram__bytes_read.sum": 0, "dram__bytes_write.sum": 1}):
            with self.subTest(samples=samples), self.assertRaisesRegex(ValueError, "DRAM sample counts"):
                with patch.dict(pair, byteSamples=samples):
                    review.check_counter_table(table, report)
        with patch.dict(pair["groups"]["aa"], PSInvocations=1920*1080-1):
            with self.assertRaisesRegex(ValueError, "full-screen draw total"):
                review.check_counter_table(table, report)
        # 三个全屏绘制的各列数值相等，调换标签也应报错。
        table[2], table[3] = table[3], table[2]
        with self.assertRaisesRegex(ValueError, "Table 4.13 labels"):
            review.check_counter_table(table, report)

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
