"""Exercise the review with deliberately false claims in memory."""
import unittest
from zipfile import ZipFile
import pymupdf

from review import HERE, STEM, coefficient, evidence, relative_spread, verify_claims


class ReviewTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with ZipFile(evidence.ARCHIVE) as z:
            cls.blocks = evidence.inputs(z)
        with pymupdf.open(HERE / (STEM + ".pdf")) as pdf:
            cls.text = {n: " ".join(pdf[n+11].get_text().split()) for n in (18, 38, 39)}
            cls.text["abstract"] = " ".join(pdf[6].get_text().split())
        cls.versions = {"1.4.305": [b.number for b in cls.blocks if b.device == "pixel6"],
                        "1.4.325": [b.number for b in cls.blocks if b.device == "rtx4060"]}

    def test_scale_invariance(self):
        self.assertEqual(coefficient((4, 0, 0, 1)), coefficient((2, 0, 0, .25)))
        with self.assertRaises(ValueError):
            coefficient((0, 0, 0, 1))

    def test_exceptions(self):
        results = relative_spread(self.blocks)["pixel6"]
        self.assertEqual(results["subpasses"]["exceptions"], [4, 10])
        self.assertEqual(results["drlr"]["exceptions"], [4, 28])

    def test_wrong_claims(self):
        self.assertEqual(verify_claims(self.text, self.blocks, self.versions)[1], 13)
        for page, real, false in [
                ("abstract", "−15.31%", "+15.31%"), ("abstract", "15.78 µs", "15.78 ms"),
                (18, "1.4.325", "1.4.305"), (38, "12 of 14", "14 of 14"),
                (38, "4.049 ms", "3.049 ms"), (39, "followed subpasses", "preceded subpasses")]:
            with self.subTest(error=false):
                altered = self.text.copy()
                self.assertIn(real, altered[page])
                altered[page] = altered[page].replace(real, false)
                with self.assertRaises(ValueError):
                    verify_claims(altered, self.blocks, self.versions)
