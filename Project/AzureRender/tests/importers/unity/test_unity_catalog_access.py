"""Account policy is compiled beside the catalog, never into a saved player record."""
from pathlib import Path
import sys
from types import SimpleNamespace
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))
from unity_preferences import assemble_preferences


class CatalogAccess(unittest.TestCase):
    def policy(self, **options):
        canvas = SimpleNamespace(options={"account": {"slot": "demo", "level": "lv", **options},
                                          "masterCatalog": {}})
        view = {}
        assemble_preferences(canvas, view, {"lv"}, lambda key, ids: key)
        return view["account"]

    def test_unconfigured_catalog_keeps_progression(self):
        self.assertEqual(self.policy(), {"slot": "demo", "level": "lv"})

    def test_explicit_policy_is_exported(self):
        for rule in ("all", "progression"):
            self.assertEqual(self.policy(catalogAccess=rule)["catalogAccess"], rule)

    def test_unknown_access_never_opens_the_catalog(self):
        for value in ("ALL", "", None, True, 1, {}):
            with self.subTest(value=value), self.assertRaises(ValueError):
                self.policy(catalogAccess=value)
