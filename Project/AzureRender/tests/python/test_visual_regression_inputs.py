"""A frozen showcase must use the same lighting input in every rendering path."""

import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import engine_paths  # Make direct execution and unittest discovery equivalent.
import run_visual_regression as regression


class VisualRegressionInputs(unittest.TestCase):
    def setUp(self):
        catalog = json.loads(regression.DEFAULT_CASES.read_bytes())
        self.defaults = catalog["defaults"]
        self.case = catalog["cases"][0]
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.capture = Path(temp.name) / "case"

    def command(self, *options):
        def capture(args):
            self.capture.mkdir()
            (self.capture / "frame_000000.png").touch()
            return regression.subprocess.CompletedProcess(args, 0)

        with patch.object(regression, "run_renderer", side_effect=capture) as launch:
            regression.render_case(Path("renderer"), self.case, self.defaults,
                                   self.capture, list(options))
            return launch.call_args.args[0]

    def test_public_catalog_pins_environment_and_preserves_renderer_options(self):
        options = ("--qa-presentation", "showcase", "--disable-bindless")
        command = self.command(*options)
        self.assertEqual(command.count("--environment"), 1)
        asset = Path(command[command.index("--environment") + 1])
        self.assertTrue(asset.samefile(regression.PROJECT_ROOT / self.defaults["environment"]["asset"]))
        self.assertEqual(regression.sha256_of(asset), self.defaults["environment"]["sha256"])
        self.assertEqual(command[-len(options):], list(options))

    def test_custom_catalog_allows_its_own_environment(self):
        self.defaults.pop("environment", None)
        command = self.command("--environment", "test.hdr")
        self.assertEqual(command.count("--environment"), 1)
        self.assertEqual(command[-1], "test.hdr")

    def test_invalid_input_fails_before_launch_or_capture_replacement(self):
        self.capture.mkdir()
        saved = self.capture / "keep.png"
        saved.touch()
        pin = self.defaults["environment"]
        for environment, options in [
            (None, []),
            ({"asset": pin["asset"]}, []),
            (dict(pin, asset="assets_public/../" + pin["asset"]), []),
            (dict(pin, asset=str(regression.PROJECT_ROOT / pin["asset"])), []),
            (dict(pin, asset="assets_public/missing.exr"), []),
            (dict(pin, sha256="0" * 64), []),
            (pin, ["--environment", "alternate.hdr"]),
        ]:
            self.defaults["environment"] = environment
            with self.subTest(input=environment, options=options), \
                    patch.object(regression, "run_renderer") as launch:
                with self.assertRaisesRegex(RuntimeError, "environment"):
                    regression.render_case(Path("renderer"), self.case, self.defaults,
                                           self.capture, options)
                self.assertTrue(saved.is_file())
                launch.assert_not_called()


if __name__ == "__main__":
    unittest.main()
