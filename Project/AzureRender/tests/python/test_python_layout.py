"""Keep the command, test and archive boundaries verifiable without a GPU."""
import ast
import re
import unittest

from engine_paths import ROOT, TESTS, TOOLS


class PythonLayoutTests(unittest.TestCase):
    def test_current_test_entries(self):
        self.assertEqual(TESTS, ROOT / "tests/python")
        self.assertEqual(sorted(TOOLS.glob("test_*.py")), [])
        self.assertTrue((TESTS / "test_package_source_review.py").is_file())
        self.assertTrue((TESTS / "test_render_review_demo.py").is_file())

    def test_direct_invocation_ignores_tools_in_the_working_directory(self):
        import subprocess
        import sys
        import tempfile
        # A discovery run can inherit the tool path from a previous suite.
        # Start each entry in a fresh interpreter, as a standalone CTest does.
        source = """import sys
from importlib import import_module
from pathlib import Path
tests, tools, entry, dependency = sys.argv[1:]
sys.path.insert(0, tests)
import_module(entry)
tool = import_module(dependency)
if not Path(tool.__file__).resolve().is_relative_to(tools):
    raise RuntimeError('Test used a different copy of ' + dependency)
if sys.path.index(tests) > sys.path.index(tools):
    raise RuntimeError('A tool took precedence over test discovery')
if Path('tools').resolve() in map(Path, sys.path):
    raise RuntimeError('Working directory changed the test search path')
"""
        entries = (("test_live_game_state", "native_render.probe_field_lab"),
                   ("test_gpu_environment", "gpu_environment"))
        with tempfile.TemporaryDirectory() as cwd:
            for entry, dependency in entries:
                with self.subTest(entry=entry):
                    result = subprocess.run(
                        [sys.executable, "-B", "-I", "-c", source, str(TESTS), str(TOOLS), entry, dependency],
                        cwd=cwd, text=True, capture_output=True, timeout=20)
                    self.assertEqual(result.returncode, 0, result.stderr)

    def test_delivery_and_platformer_have_distinct_test_cases(self):
        import test_platformer_long_run
        import test_playable_delivery_rules

        loader = unittest.TestLoader()
        for module in (test_playable_delivery_rules, test_platformer_long_run):
            cases = loader.loadTestsFromModule(module)
            self.assertGreater(cases.countTestCases(), 0)
            for group in cases:
                for test in group:
                    self.assertEqual(test.__class__.__module__, module.__name__, test.id())

    def test_active_player_suites_use_independent_sessions(self):
        for source in TESTS.glob("test_*.py"):
            if source.name in {"test_tool_archive.py", "test_python_layout.py", "test_build_provenance.py"}:
                continue
            text = source.read_text(encoding="utf-8-sig")
            with self.subTest(test=source.name):
                self.assertNotRegex(text, r"(?m)^\s*(?:import|from) (?:npr_room|test_notes_player|test_original_music_player|test_pomodoro_runtime)\b")
                self.assertNotRegex(text, r"sys\.path\.insert\(.*archive[/\\]npr_room")

    def test_interface_catalog_includes_the_implementation_behind_each_cli_entry(self):
        import json

        catalog = ROOT / "docs/plans/engine-evolution-manifest.json"
        for item in json.loads(catalog.read_text(encoding="utf-8-sig"))["items"]:
            sources = {ROOT / path for path in item["implementation"]["interfaceFiles"]}
            for entry in sources:
                if entry.parent != TOOLS or entry.suffix != ".py":
                    continue
                for implementation in (TOOLS / "cli").glob("*/" + entry.name):
                    with self.subTest(item=item["id"], entry=entry.name):
                        self.assertIn(implementation, sources)

    def test_live_test_registrations(self):
        cmake = [ROOT / "CMakeLists.txt", *sorted((ROOT / "cmake").glob("*.cmake")),
                 *sorted((ROOT / "tests/cmake").glob("*.cmake")),
                 *sorted((ROOT / "src/app/cmake").glob("*.cmake")), TOOLS / "run_release_gate.cmake",
                 TOOLS / "cli/release/run_release_gate.cmake", TOOLS / "check_docs.sh"]
        for script in cmake:
            text = script.read_text(encoding="utf8")
            with self.subTest(script=script.relative_to(ROOT)):
                self.assertNotRegex(text, r"\btools[/\\]test_\w+\.py\b")
                self.assertNotRegex(text, r'discover -s [^\s]*[/\\]tools["\s]')
                for name in re.findall(r"\btests/python/(test_[\w*]+\.py)\b", text):
                    self.assertTrue(list(TESTS.glob(name)), name)

    def test_review_archive_contains_registered_inputs(self):
        from package_source_review import selected

        # This CMake fragment is shipped with BUILD_TESTING in the compact review bundle.
        checks = ROOT / "tests/cmake/RenderEssentials.cmake"
        sources = set(re.findall(r"\b(?:tools|tests)/[\w./+-]+\.(?:cpp|py)\b",
                                 checks.read_text(encoding="utf8")))
        self.assertIn("tests/python/test_render_review_demo.py", sources)
        sources.update(("tests/python/engine_paths.py", "cmake/AzurePluginCatalog.cmake",
                        "cmake/AzurePluginCatalog.hpp.in", "docs/acceptance/render-core/view.json"))
        if "tests/render/MeshCameraTests.cpp" in sources:
            sources.add("assets_public/scene_inspector/assets/cube.gltf")
        for name in sorted(sources):
            with self.subTest(source=name):
                self.assertTrue(selected(name))
                self.assertTrue((ROOT / name).is_file())

    def test_commands_do_not_execute_a_test_to_import_helpers(self):
        sources = [*TOOLS.glob("*.py"), *(TOOLS / "fixtures").glob("*.py"),
                   *(TOOLS / "native_render").glob("*.py"), *(TOOLS / "cli").rglob("*.py")]
        bad = []
        for source in sorted(sources):
            if source.name.startswith("test_"):
                continue
            code = ast.parse(source.read_text(encoding="utf-8-sig"), filename=str(source))
            for node in ast.walk(code):
                if isinstance(node, ast.Import):
                    names = [a.name for a in node.names]
                elif isinstance(node, ast.ImportFrom):
                    names = [node.module or "", *(a.name for a in node.names if not node.module)]
                else:
                    continue
                for name in names:
                    if name.split(".")[-1].startswith("test_"):
                        bad.append((str(source.relative_to(ROOT)), node.lineno, name))
        self.assertEqual(bad, [])


if __name__ == "__main__":
    unittest.main()
