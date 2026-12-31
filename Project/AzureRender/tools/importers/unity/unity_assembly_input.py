"""A content-checked handoff between source compilation and the final assembly pass."""
from __future__ import annotations

from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
import json
from pathlib import Path
import re
import sys
import tempfile

from unity_runtime_files import RUNTIME


_MAGIC = b"AzureRender.UnityAssembly/1\n"
_MAX = 64 * 1024 * 1024
_MUTABLE = re.compile(r"unity-canvas-[a-zA-Z0-9_-]+\.(azluadata|rcss)$")


def _digest(path):
    result = sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            result.update(chunk)
    return result.hexdigest()


def _revision():
    folder = Path(__file__).parent
    files = [*folder.glob("*.py"), *RUNTIME.glob("*.lua")]
    if not (RUNTIME / "unity_controls.lua").is_file():
        raise FileNotFoundError(f"Missing Unity runtime library: {RUNTIME}")
    return {f.name: _digest(f) for f in sorted(files)}


def _producers(revision):
    # Record late imports after the whole Canvas has been assembled. Modules
    # loaded earlier in a long-running host are treated conservatively as inputs.
    loaded = set()
    for module in tuple(sys.modules.values()):
        file = vars(module).get("__file__") if isinstance(module, type(sys)) else None
        if isinstance(file, str):
            name = Path(file).name
            if name in revision:
                loaded.add(name)
    return sorted(k for k in revision if k.endswith(".lua") or k in loaded)


def _compatible(expected, actual, producers):
    if not isinstance(expected, dict) or expected.keys() != actual.keys():
        return False
    # Legacy checkpoints have no producer list and must match every file.
    if producers is None:
        return expected == actual
    mandatory = {k for k in expected if k.endswith(".lua")}
    mandatory.add(Path(__file__).name)
    if (not isinstance(producers, list) or not all(isinstance(k, str) for k in producers)
            or not mandatory <= set(producers) <= expected.keys()):
        return False
    return all(expected[k] == actual[k] for k in producers)


class AssemblyInput:
    """The handoff is valid for one base package and one complete set of source hashes."""
    def __init__(self, path, package, project, spec):
        self.path = Path(path)
        self.project = project
        self.assets = (package / "assets").resolve(strict=True)
        if (self.path.is_symlink() or not self.path.parent.is_dir() or self.path.resolve().is_relative_to(package)
                or self.path.resolve().is_relative_to(project.root)):
            raise ValueError("Keep assembly input outside the source and published package")
        self.stamp = {"root": str(project.root), "package": str(package), "compiler": _revision(), "rule": spec,
                      "manifest": _digest(package / "unity-import.json")}
        settings = project.root / "ProjectSettings" / "EditorBuildSettings.asset"
        if settings.is_file():
            self.stamp["order"] = _digest(settings)
        # Include added and removed Unity assets even when the selected file names did not change.
        inventory = sha256()
        for guid, item in sorted(project.paths.items()):
            inventory.update((guid + ":" + item.relative_to(project.root).as_posix() + "\n").encode("utf8"))
        self.stamp["assets"] = inventory.hexdigest()

    def _file(self, name):
        path = self.assets / name
        if (not name or Path(name).name != name or path.is_symlink() or path.resolve().parent != self.assets
                or path.resolve().name != name):
            raise ValueError("Expected a local compiled asset")
        return path

    def _payload(self):
        if (self.path.is_symlink() or not self.path.is_file() or self.path.stat().st_size > _MAX):
            raise ValueError("Invalid assembly input")
        raw = self.path.read_bytes()
        if not raw.startswith(_MAGIC):
            raise ValueError("Assembly input path occupied")
        sig, _, content = raw[len(_MAGIC):].partition(b"\n")
        return json.loads(content) if sig == sha256(content).hexdigest().encode("ascii") else None

    def record(self, ui, options, catalog):
        if self.path.exists():
            self._payload()
        mutable, outputs = {}, {}
        for doc in ui:
            for key in ("table", "rcss", "rml", "controls", "script", "librarySet"):
                if key not in doc:
                    continue
                name = doc[key].removeprefix("assets:/")
                path = self._file(name)
                if _MUTABLE.fullmatch(name):
                    mutable[name] = path.read_bytes().decode("utf8")
                else:
                    outputs[name] = _digest(path)
        for path in self.assets.iterdir():
            name = path.name
            if name.startswith(("ui-sprite-", "unity-", "runtime-", "screen-")) and path.suffix in (".png", ".lua"):
                outputs[name] = _digest(self._file(name))
            if name in ("master-index.json", "master-runtime.azluadata", "project-data-manifest.json",
                        "project-data.azluadata"):
                outputs[name] = _digest(self._file(name))
        if "master-index.json" in outputs:
            audio = json.loads(self._file("master-index.json").read_bytes())["audio"]
            for clip in audio.values():
                outputs[clip["asset"].removeprefix("assets:/")] = clip["sha256"]
        revision = self.stamp["compiler"]
        producers = _producers(revision)
        if not _compatible(revision, _revision(), producers):
            raise ValueError("Compiler changed while preparing the Canvas")
        data = {"stamp": self.stamp, "producers": producers, "sources": self.project.dependencies,
                "outputs": outputs, "initial": mutable, "arguments": [ui, options, catalog]}
        raw = json.dumps(data, ensure_ascii=False, allow_nan=False, separators=(",", ":")).encode("utf8")
        header = _MAGIC + sha256(raw).hexdigest().encode("ascii") + b"\n"
        if len(raw) + len(header) > _MAX:
            raise ValueError("Assembly input exceeds size limit")
        with tempfile.NamedTemporaryFile(dir=self.path.parent, delete=False) as stream:
            staging = Path(stream.name)
            stream.write(header)
            stream.write(raw)
        try:
            staging.replace(self.path)
        finally:
            staging.unlink(missing_ok=True)

    def restore(self):
        if not self.path.exists():
            return None
        data = self._payload()
        if not data:
            return None
        previous = data.get("stamp", {})
        compiler = self.stamp["compiler"]
        if (not isinstance(previous, dict) or dict(previous, compiler=compiler) != self.stamp
                or not _compatible(previous.get("compiler", {}), compiler, data.get("producers"))):
            return None
        sources = data["sources"]

        def unchanged(item):
            name, expected = item
            path = (self.project.root / name).resolve()
            if not path.is_relative_to(self.project.assets):
                raise ValueError("Assembly source outside Unity Assets")
            return path.is_file() and _digest(path) == expected

        def valid(item):
            name, expected = item
            path = self._file(name)
            return path.is_file() and _digest(path) == expected

        with ThreadPoolExecutor(max_workers=6) as pool:
            if not all(pool.map(unchanged, sources.items())) or not all(pool.map(valid, data["outputs"].items())):
                return None
        if not all(_MUTABLE.fullmatch(name) for name in data["initial"]):
            raise ValueError("Only Canvas tables and styles are mutable")
        targets = [(self._file(k), v.encode("utf8")) for k, v in data["initial"].items()]
        for path, raw in targets:
            path.write_bytes(raw)
        self.project.dependencies.update(sources)
        return data["arguments"]
