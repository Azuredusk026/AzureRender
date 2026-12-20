"""Keep the reader site separate from source archives and workstation output."""

from pathlib import Path
import posixpath
import subprocess
from urllib.parse import quote, unquote, urlsplit, urlunsplit
from xml.etree.ElementTree import SubElement

from markdown.extensions import Extension
from markdown.treeprocessors import Treeprocessor
from mkdocs.structure.files import File, Files


GRAPH_VIEWER = "examples/render-graph/inspect.html"


def evidence(path):
    return "evidence" in path.split("/")[:-1]


def on_files(files, *, config):
    # Preserve the evidence write-ups. Link large data sets to the repository
    # instead of copying every capture, archive and nested source snapshot.
    pages = Files(file for file in files if file.is_documentation_page() or not evidence(file.src_uri))
    # Serve the same offline viewer that ships with the source archive.
    viewer = Path(config.docs_dir).parent / GRAPH_VIEWER
    pages.append(File.generated(config, GRAPH_VIEWER, abs_src_path=str(viewer)))
    return pages


class SourceLinks(Extension):
    def __init__(self, repo_url, prefix, tracked):
        super().__init__()
        self.url = repo_url.rstrip("/")
        self.prefix = prefix
        self.tracked = tracked
        self.page = ""

    def extendMarkdown(self, md):
        # Resolve after inline parsing and before MkDocs validates local paths.
        md.treeprocessors.register(ResolveLinks(md, self), "azure_source_paths", 3)


class ResolveLinks(Treeprocessor):
    def __init__(self, md, links):
        super().__init__(md)
        self.links = links

    def run(self, root):
        docs = self.links.prefix + "docs/"
        directory = posixpath.dirname(docs + self.links.page)
        for element in root.iter():
            if element.tag not in ("a", "img"):
                continue
            attr = "src" if element.tag == "img" else "href"
            url = urlsplit(element.get(attr, ""))
            if url.scheme or url.netloc or not url.path or url.path.startswith("/"):
                continue
            target = posixpath.normpath(posixpath.join(directory, unquote(url.path)))
            if target == self.links.prefix + GRAPH_VIEWER:
                path = posixpath.relpath(docs + GRAPH_VIEWER, directory)
                element.set(attr, urlunsplit(("", "", path, url.query, url.fragment)))
                continue
            local = ("../FYP-coordination/", self.links.prefix + "build/", self.links.prefix + "assets_private/")
            if target.startswith(local):
                if element.tag == "img":
                    element.text = element.get("alt", "")
                element.tag = "span"
                element.attrib.clear()
                SubElement(element, "small").text = "（本机资料）"
                continue
            if target.startswith(docs) and (not evidence(target) or target.endswith(".md")):
                # Some Markdown sources leave docs/ and return via the engine root.
                if unquote(url.path).startswith("../") and "/docs/" in url.path:
                    path = quote(posixpath.relpath(target, directory))
                    element.set(attr, urlunsplit(("", "", path, url.query, url.fragment)))
                continue
            if target not in self.links.tracked:
                continue  # Missing inputs still fail strict site builds.
            binary = target.lower().endswith((".zip", ".gz", ".mp4", ".png", ".jpg", ".webp", ".pdf"))
            mode = "raw" if binary or element.tag == "img" else "blob"
            address = f"{self.links.url}/{mode}/main/{quote(target)}"
            element.set(attr, urlunsplit(("", "", address, url.query, url.fragment)))


def on_config(config):
    engine = Path(config.docs_dir).parent
    root = Path(subprocess.check_output(["git", "-C", engine, "rev-parse", "--show-toplevel"],
                                        encoding="utf-8").strip())
    tracked = subprocess.check_output(["git", "-C", root, "ls-files", "-z"]).decode().split("\0")
    prefix = engine.relative_to(root).as_posix() + "/"
    config.markdown_extensions.append(SourceLinks(config.repo_url, prefix, set(tracked)))


def on_page_markdown(markdown, *, page, config, files):
    for extension in config.markdown_extensions:
        if isinstance(extension, SourceLinks):
            extension.page = page.file.src_uri
            break
