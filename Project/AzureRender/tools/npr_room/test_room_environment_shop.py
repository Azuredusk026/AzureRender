"""Environment preview provenance, assembly and rejection paths."""

from pathlib import Path
from tempfile import TemporaryDirectory
from unittest import TestCase
from unittest.mock import patch

from . import room_environment_shop as shop
from .room_graphics_live import materialize


class EnvironmentShopTests(TestCase):
    def test_explicit_source_required(self):
        for value in (True, 1, "yes"):
            with self.assertRaisesRegex(ValueError, "Environment shop"):
                materialize(None, None, None, None, "task", interactive_tier=1, environment_shop=value)

    def test_grant_and_unlock_catalog_have_separate_pins(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            grant, lock = root / shop.GRANT, root / shop.CATALOG
            for path in (grant, lock):
                path.parent.mkdir(parents=True)
                path.write_text("{}", encoding="utf8")
            with self.assertRaisesRegex(ValueError, "OneTimePointGrantService"):
                shop.assemble(root, root, {}, {})
            pin = shop.digest("{}")
            with patch.object(shop, "GRANT_HASH", pin):
                with self.assertRaisesRegex(ValueError, "unlock-catalog"):
                    shop.assemble(root, root, {}, {})
                with patch.object(shop, "CATALOG_HASH", pin):
                    for src, edits in [({}, {}), ({shop.AMBIENT: grant}, {shop.AMBIENT: ""})]:
                        with self.assertRaisesRegex(ValueError, "one environment controller"):
                            shop.assemble(root, root, src, edits)
                    with self.assertRaisesRegex(ValueError, "Unexpected environment controller"):
                        shop.assemble(root, root, {shop.AMBIENT: grant}, {})

    def test_match_all_seven_prices(self):
        rules = {"view" + str(i): {"cost": i + 3, "policy": "purchase" if i < 7 else "always"}
                 for i in range(46)}
        program = "local wallet_catalog = {" + ",".join(
            f'["view{i}"]={{{i+3},""}}' for i in range(7)) + "}"
        rules["view1"]["cost"] += 1
        with patch.object(shop, "AMBIENT_SHA", shop.digest(program)):
            with self.assertRaisesRegex(ValueError, "price mismatch"):
                shop.bind(program, {"environment": rules})

    def test_require_exactly_one_controller_and_window_dependencies(self):
        pin = "a" * 64
        files = {shop.AMBIENT: pin}
        inv = dict(overrides=["other", shop.AMBIENT], storyWindows=True, environmentShop=pin)
        self.assertEqual(shop.verify(inv, files)["overrides"], ["other"])
        self.assertEqual(inv["overrides"], ["other", shop.AMBIENT])
        for changes in ({"overrides": []}, {"overrides": shop.AMBIENT}, {"overrides": [shop.AMBIENT] * 2},
                        {"storyWindows": 1}, {"environmentShop": "b" * 64}, {"environmentShop": True}):
            with self.assertRaises(ValueError):
                shop.verify({**inv, **changes}, files)
        for bad in (shop.AMBIENT_SHA, "A" * 64, "a" * 63, ""):
            with self.assertRaises(ValueError):
                shop.verify({**inv, "environmentShop": bad}, {shop.AMBIENT: bad})
        with self.assertRaises(ValueError):
            shop.verify(inv, {})
