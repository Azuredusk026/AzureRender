"""Exercise the source review boundary with disposable Git histories."""

import engine_paths  # Shared tool imports for direct runs and discovery.
import json
from pathlib import Path
import subprocess
import unittest
from zipfile import ZipFile, ZipInfo

from fixtures.maintenance import temporary_git_checkout
import package_source_review as review


def commit(root, files):
    for name, value in files.items():
        path = root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(value)
    git = ["git", "-C", str(root)]
    subprocess.run([*git, "add", "."], check=True)
    subprocess.run([*git, "-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid",
                    "commit", "-qm", "fixture"], check=True)


class SourceReviewTests(unittest.TestCase):
    def test_source_scope_requires_reviewed_components_and_portable_paths(self):
        self.assertTrue(review.selected("examples/render-only/create_demo.py"))
        self.assertTrue(review.selected("tools/package_source_review.py"))
        self.assertTrue(review.selected("tools/cli/release/package_source_review.py"))
        self.assertTrue(review.selected("tests/HotReloadTests.cpp"))
        self.assertTrue(review.selected("tests/ProcessRunnerTests.cpp"))
        for name in ("src/scenes/BlackholeSceneRenderer.cpp", "src/scenes/BlackholeSceneRenderer.hpp",
                     "shaders/blackhole.frag", "shaders/blackhole_taa.frag", "shaders/blackhole_composite.frag",
                     "src/con.cpp", "src/Private./secret.hpp", "src/../test.cpp", "src//abc.cpp"):
            with self.subTest(path=name):
                self.assertFalse(review.selected(name))

    def test_pack_uses_only_the_committed_tree_and_is_reproducible(self):
        with temporary_git_checkout() as root:
            files = {name: b"fixture" for name in review.REQUIRED}
            files.update({
                "src/render/Pass.cpp": b"committed",
                "examples/render-only/ReviewRoot.cmake": b"project(AzureRender)",
                "examples/render-only/README.md": b"[Pass](../../src/render/Pass.cpp)",
                "CMakeLists.txt": b"full workspace",
                "assets_private/model.glb": b"private",
                "assets_public/other.gltf": b"unlisted",
                "examples/exploration/ExplorationModule.cpp": b"game",
                "managed/EngineBindings/obj/log.json": b"cache",
                "src/render/tests/Private.cpp": b"unsupported",
                "shaders/old.spv": b"stale",
                "src/render/.env": b"local",
                "build/log.txt": b"log",
            })
            commit(root, files)
            (root / "src/render/Pass.cpp").write_bytes(b"pending")
            (root / "src/render/Untracked.cpp").write_bytes(b"untracked")
            output = root / "first.zip"
            report = review.package(root, output)
            self.assertEqual(report, review.verify(output))
            with ZipFile(output) as archive:
                files = set(archive.namelist())
                self.assertEqual(files, set(report["files"]) | {review.MANIFEST})
                self.assertEqual(archive.read("src/render/Pass.cpp"), b"committed")
                self.assertEqual(archive.read("CMakeLists.txt"), b"project(AzureRender)")
                self.assertEqual(archive.read("README.md"), b"[Pass](src/render/Pass.cpp)")
                self.assertFalse(any(p.startswith(("examples/exploration/", "build/", "assets_private/"))
                                     for p in files))
                self.assertFalse(files.intersection({"src/render/Untracked.cpp", "src/render/tests/Private.cpp",
                    "managed/EngineBindings/obj/log.json", "shaders/old.spv", "src/render/.env",
                    "assets_public/other.gltf"}))
            self.assertRaises(FileExistsError, review.package, root, output)
            copy = root / "second.zip"
            review.package(root, copy)
            self.assertEqual(output.read_bytes(), copy.read_bytes())

    def test_document_reference_must_be_readable_in_the_archive(self):
        with temporary_git_checkout() as root:
            files = {name: b"fixture" for name in review.REQUIRED}
            files["docs/architecture/frame-walkthrough.md"] = (
                b"[header](../../src/render/Frame.hpp#frame) [local](#top) "
                b"[external](https://example.org/engine)"
            )
            commit(root, files)
            archive = root / "review.zip"
            with self.assertRaisesRegex(ValueError, "documentation link"):
                review.package(root, archive)
            self.assertFalse(archive.exists())
            commit(root, {"src/render/Frame.hpp": b"#pragma once"})
            review.package(root, archive)
            self.assertTrue(archive.exists())

    def test_machine_paths_and_private_content_are_rejected_before_writing(self):
        with temporary_git_checkout() as root:
            commit(root, {name: b"fixture" for name in review.REQUIRED})
            for index, content in enumerate((b"X:/Users/fixture/model",
                                             b"textures/assets_private/mask.png",
                                             b"-----BEGIN PRIVATE KEY-----")):
                with self.subTest(case=index):
                    commit(root, {"src/assets/Location.hpp": content})
                    output = root / f"source-{index}.zip"
                    with self.assertRaisesRegex(ValueError, "Location.hpp"):
                        review.package(root, output)
                    self.assertFalse(output.exists())

    def test_missing_required_source_does_not_publish(self):
        with temporary_git_checkout() as root:
            commit(root, {"src/render/Pass.cpp": b"pass"})
            output = root / "review.zip"
            with self.assertRaisesRegex(ValueError, "Missing"):
                review.package(root, output)
            self.assertFalse(output.exists())

    def test_release_verification_pins_the_exact_git_tree(self):
        with temporary_git_checkout() as root:
            commit(root, {name: b"fixture" for name in review.REQUIRED})
            source = root / "review.zip"
            initial = review.package(root, source)
            commit(root, {"src/render/Pass.cpp": b"new"})
            self.assertEqual(review.verify_revision(source, root, initial["commit"]), initial)
            with self.assertRaisesRegex(ValueError, "revision"):
                review.verify_revision(source, root, "HEAD")
            # A self-consistent manifest cannot establish provenance on its own.
            newer = root / "second.zip"
            report = review.package(root, newer)
            altered = root / "altered.zip"
            report["commit"] = initial["commit"]
            with ZipFile(newer) as old, ZipFile(altered, "w") as archive:
                for name in old.namelist():
                    archive.writestr(name, json.dumps(report) if name == review.MANIFEST else old.read(name))
            self.assertEqual(review.verify(altered), report)
            with self.assertRaisesRegex(ValueError, "revision"):
                review.verify_revision(altered, root, initial["commit"])

    def test_verify_rejects_links_even_when_their_content_matches(self):
        with temporary_git_checkout() as root:
            commit(root, {name: b"fixture" for name in review.REQUIRED})
            source = root / "review.zip"
            review.package(root, source)
            dest = root / "bad.zip"
            with ZipFile(source) as old, ZipFile(dest, "w") as archive:
                for name in old.namelist():
                    entry = ZipInfo(name)
                    entry.create_system = 3
                    entry.external_attr = (0o120777 if name == "README.md" else 0o100644) << 16
                    archive.writestr(entry, old.read(name))
            with self.assertRaises(ValueError):
                review.verify(dest)

    def test_archive_rejects_changed_bytes_extra_paths_and_unsafe_names(self):
        with temporary_git_checkout() as root:
            commit(root, {name: b"fixture" for name in review.REQUIRED})
            original = root / "review.zip"
            review.package(root, original)
            with ZipFile(original) as archive:
                data = {name: archive.read(name) for name in archive.namelist()}
            for n, name in enumerate(("README.md", "../escaped.cpp", "src/render/extra.cpp",
                                      "C:/file.cpp", "assets_private/a.png", "src\\alternate.hpp")):
                with self.subTest(name=name):
                    dest = root / f"case-{n}.zip"
                    with ZipFile(dest, "w") as archive:
                        for path, content in {**data, name: b"changed"}.items():
                            archive.writestr(path, content)
                    with self.assertRaises(ValueError):
                        review.verify(dest)

    def test_path_that_is_not_in_scope_cannot_be_admitted_by_rewriting_the_manifest(self):
        with temporary_git_checkout() as root:
            commit(root, {name: b"fixture" for name in review.REQUIRED})
            source = root / "review.zip"
            report = review.package(root, source)
            dest = root / "bad.zip"
            with ZipFile(source) as old, ZipFile(dest, "w") as archive:
                for name in old.namelist():
                    if name != review.MANIFEST:
                        archive.writestr(name, old.read(name))
                extra = "assets_public/unlisted.glb"
                archive.writestr(extra, old.read("README.md"))
                report["files"][extra] = report["files"]["README.md"]
                archive.writestr(review.MANIFEST, json.dumps(report))
            with self.assertRaises(ValueError):
                review.verify(dest)


if __name__ == "__main__":
    unittest.main()
