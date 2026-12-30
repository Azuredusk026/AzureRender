"""Verify the per-suite selection and aggregation contract without launching an editor."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import contextlib
import io
import os
import unittest
from unittest.mock import patch
from xml.etree import ElementTree

from editor_gpu_groups import select, verify


class Coverage(unittest.TestCase):
    suite = "AzureEditor.WorkspaceGpu"
    groups = ("dpi", "input", "dock")

    def choose(self, setting, inputs=None):
        with patch.dict(os.environ, {}, clear=True):
            if setting is not None:
                os.environ["AZURE_EDITOR_GPU_GROUPS"] = setting
            return select(self.suite, __file__, self.groups, inputs=inputs)

    def case(self, keys, inputs=None):
        log = io.StringIO()
        with contextlib.redirect_stdout(log):
            chosen = self.choose(self.suite + "=" + keys, inputs)
        self.assertEqual(set(chosen), set(keys.split(",")))
        case = ElementTree.Element("testcase", name=self.suite, status="run")
        ElementTree.SubElement(case, "system-out").text = log.getvalue()
        return case

    def test_default(self):
        self.assertEqual(self.choose(None), self.groups)

    def test_reject_bad_selection(self):
        for value in ("", "Other=input", self.suite + "=", self.suite + "=input,input", self.suite + "=unknown"):
            with self.subTest(value=value), self.assertRaises(ValueError):
                self.choose(value)

    def test_complete_only(self):
        first, second = self.case("input,dpi"), self.case("dock")
        self.assertEqual(verify(self.suite, [first, second]), sorted(self.groups))
        for cases in ([], [first], [second, first, first]):
            with self.assertRaises(ValueError):
                verify(self.suite, cases)

    def test_reject_mixed_builds(self):
        first, second = self.case("dpi,input"), self.case("dock")
        log = second.find("system-out")
        log.text = log.text.replace('"executableSha256":"', '"executableSha256":"other-')
        with self.assertRaises(ValueError):
            verify(self.suite, [first, second])

    def test_require_matching_inputs_across_groups(self):
        first = self.case("dpi", {"shaders": {"b": "2", "a": "1"}, "reference": "ref"})
        same = self.case("input,dock", {"reference": "ref", "shaders": {"a": "1", "b": "2"}})
        self.assertEqual(verify(self.suite, [first, same]), sorted(self.groups))
        for inputs in (None, {"reference": "ref", "shaders": {"a": "1", "b": "3"}},
                       {"reference": "changed", "shaders": {"a": "1", "b": "2"}}):
            with self.subTest(inputs=inputs), self.assertRaises(ValueError):
                verify(self.suite, [first, self.case("input,dock", inputs)])

    def test_require_success_and_manifest(self):
        for child in ("error", "failure", "skipped", "system-out"):
            case = self.case("dpi,input,dock")
            if child == "system-out":
                case.remove(case.find(child))
            else:
                ElementTree.SubElement(case, child)
            with self.assertRaises(ValueError):
                verify(self.suite, [case])


if __name__ == "__main__":
    unittest.main()
