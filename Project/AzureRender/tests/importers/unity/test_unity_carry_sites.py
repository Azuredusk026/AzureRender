"""A carried object can be temporarily moved to another equipable surface."""
import unittest
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"))
from unity_carry_sites import destinations


class Destinations(unittest.TestCase):
    source = """
        public void Take() {origin.gameObject.SetActive(value:false);hand.gameObject.SetActive(value:true);}
        public void Reset() {hand.gameObject.SetActive(false);box.gameObject.SetActive(false);
                             origin.gameObject.SetActive(true);}
        public void Store() {hand.gameObject.SetActive(false);box.gameObject.SetActive(true);
                              visual.Attach(box.transform);}
        public void Retrieve() {box.gameObject.SetActive(false);hand.gameObject.SetActive(true);}
        public void Another() {part.gameObject.SetActive(true);}
    """

    def test_balanced_secondary_target_is_from_the_clear_handler(self):
        self.assertEqual(destinations(self.source, ("Take", "Reset"), {"Store", "Retrieve"}),
                         ("origin", "hand", {"box": ("Store", "Retrieve")}))

    def test_unknown_duplicated_or_asymmetric_transfer_is_rejected(self):
        for source in (self.source.replace("box.gameObject", "other.gameObject", 1),
                       self.source.replace("Retrieve", "Skip"),
                       self.source+"public void Copy(){hand.gameObject.SetActive(false);"
                                   "box.gameObject.SetActive(true);}",
                       self.source.replace("origin.gameObject.SetActive(true)", "box.gameObject.SetActive(true)")):
            with self.subTest(source=source), self.assertRaises(ValueError):
                destinations(source, ("Take", "Reset"), {"Store", "Retrieve", "Copy"})
