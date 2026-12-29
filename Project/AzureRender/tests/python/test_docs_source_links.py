"""Check the distinction between reader pages, repository files and local evidence."""

import engine_paths
from pathlib import Path
from types import SimpleNamespace
import unittest

import markdown
from mkdocs.structure.files import Files

from docs_source_links import GRAPH_VIEWER, SourceLinks, on_files


class SourceLinkTests(unittest.TestCase):
    def setUp(self):
        self.links = SourceLinks("https://github.com/sample/engine/", "Project/AzureRender/", {
            "Project/AzureRender/src/render/Frame.cpp", "Project/AzureRender/docs/evidence/data set.zip",
            "Project/AzureRender/docs/evidence/probe.json", "Project/AzureRender/docs/evidence/chart.png",
            "Project/AzureRender/assets_private/test.log", "AGENT.md",
            "Project/AzureRender/examples/render-graph/inspect.html",
        })
        self.links.page = "architecture/path.md"

    def render(self, source):
        return markdown.markdown(source, extensions=["fenced_code", self.links])

    def test_source_path_and_repository_root(self):
        html = self.render("[frame](../../src/render/Frame.cpp#L7) [policy](../../../../AGENT.md)")
        self.assertIn('href="https://github.com/sample/engine/blob/main/Project/AzureRender/src/render/Frame.cpp#L7"', html)
        self.assertIn('href="https://github.com/sample/engine/blob/main/AGENT.md"', html)

    def test_docs_links_and_non_links(self):
        html = self.render("[intro](../../docs/index.md#intro) [self](#title) [other](https://example.org/a)\n"
                           "\n`[code](../../src/render/Frame.cpp)`")
        self.assertIn('href="../index.md#intro"', html)
        self.assertIn('href="#title"', html)
        self.assertIn('href="https://example.org/a"', html)
        self.assertIn("<code>[code](../../src/render/Frame.cpp)</code>", html)

    def test_graph_viewer_runs_in_the_site_from_both_depths(self):
        for page, prefix in (("architecture/path.md", "../"), ("acceptance/render-core/page.md", "../../")):
            with self.subTest(page=page):
                self.links.page = page
                suffix = "examples/render-graph/inspect.html?mode=queue#resource"
                html = self.render(f"[viewer]({prefix}../{suffix})")
                self.assertIn(f'href="{prefix}{suffix}"', html)

    def test_evidence_is_linked_to_version_control(self):
        html = self.render("[archive](../evidence/data%20set.zip) [json](../evidence/probe.json) "
                           "![chart](../evidence/chart.png)")
        self.assertIn("/raw/main/Project/AzureRender/docs/evidence/data%20set.zip", html)
        self.assertIn("/blob/main/Project/AzureRender/docs/evidence/probe.json", html)
        self.assertIn("/raw/main/Project/AzureRender/docs/evidence/chart.png", html)

    def test_private_targets_are_identified_without_publishing_paths(self):
        for path in ("../../assets_private/test.log", "../../build/run/metrics.json",
                     "../../../../../FYP-coordination/results.txt"):
            with self.subTest(path=path):
                html = self.render("[**proof**](" + path + ")")
                self.assertIn("<strong>proof</strong>", html)
                self.assertIn("本机资料", html)
                self.assertNotIn("href=", html)
                self.assertNotIn(path, html)

    def test_missing_file_is_left_for_strict_validation(self):
        for href in ("../../src/not-found.cpp", "../evidence/missing.json", "missing.md", "../evidence/report.md"):
            self.assertIn('href="' + href + '"', self.render("[target](" + href + ")"))

    def test_only_non_page_evidence_leaves_the_site(self):
        files = [SimpleNamespace(src_uri=p, is_documentation_page=lambda p=p: p.endswith(".md"))
                 for p in ("evidence/assets.bin", "case/evidence/report.md", "case/preview.png", "index.md")]
        engine = engine_paths.ROOT
        config = SimpleNamespace(docs_dir=str(engine / "docs"), site_dir="site", use_directory_urls=True,
                                 plugins=SimpleNamespace(_current_plugin="docs_source_links"))
        pages = on_files(Files(files), config=config)
        self.assertEqual([f.src_uri for f in pages],
                         ["case/evidence/report.md", "case/preview.png", "index.md", GRAPH_VIEWER])
        self.assertEqual(pages.get_file_from_path(GRAPH_VIEWER).content_bytes, (engine / GRAPH_VIEWER).read_bytes())


if __name__ == "__main__":
    unittest.main()
