"""Binary story props come from the configured source switch and renderer hierarchy."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3]/"tools"/"importers"/"unity"))


SOURCE = """
public enum CapType { Bare=0, Visor=7 }
public void SetCap(CapType type) {
    switch (type) {
        case CapType.Bare: Off(); break;
        case CapType.Visor: On(); break;
    }
}
void Off() {
    _visor.SetActive(false);
    _hair.SetBlendShapeWeight(3, 5f);
}
void On() {
    // _other.SetActive(value: true);
    _visor.SetActive(value: true);
    _hair.SetBlendShapeWeight(3, 85f);
    _accessories.RemoveTallHeadphones();
}
"""
SWAP = """
public void RemoveTallHeadphones() {
    if (table.GetSkinsByModel(DecorationModelType.Tall).Any(x => x.active)) {
        ChangeDecoration(DecorationSkinType.Short, isSave:false);
    }
}
"""


class Costumes(unittest.TestCase):
    def test_switch_binds_the_real_enum_replacement_and_shape_index(self):
        from unity_costume import switches
        spec = switches(SOURCE, SWAP, "CapType", "SetCap")
        self.assertEqual(spec, {"active":"Visor", "inactive":"Bare", "object":"_visor", "renderer":"_hair",
                                "target":3, "values":[.05,.85], "swap":{"model":"Tall", "skin":"Short"}})

    def test_inconsistent_pair_or_permanent_changes_are_rejected(self):
        from unity_costume import switches
        for change, swap in ((SOURCE.replace("3, 5f", "1, 5f"), SWAP),
                             (SOURCE.replace("85f", "120f"), SWAP),
                             (SOURCE.replace("_visor.SetActive(false)", "_second.SetActive(false)"), SWAP),
                             (SOURCE, SWAP.replace("false", "true"))):
            with self.assertRaises(ValueError):
                switches(change, swap, "CapType", "SetCap")
