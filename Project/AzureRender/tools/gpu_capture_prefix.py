"""Read a content-pinned contiguous capture prefix and validate it with the live suite."""
import hashlib
import json
import os
from pathlib import Path
import sys


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def state(program, script, plan, settings):
    program = Path(program).resolve()
    helper = Path(__file__).resolve()
    suite = Path(script).resolve()
    engine = helper.parents[1]
    roots = (suite.parent, helper.parent, engine / "archive", engine / "tests/python")
    files = {program, suite, helper, helper.with_name("gpu_capture_batch.py")}
    local_batch = suite.with_name("gpu_capture_batch.py")
    if local_batch.is_file():
        files.add(local_batch)
    files.update(program.parent.glob("*.dll"))
    files.update((program.parent / "shaders").rglob("*.spv"))
    for module in list(sys.modules.values()):
        value = getattr(module, "__file__", None)
        if not value:
            continue
        path = Path(value)
        if path.suffix == ".py" and any(path.is_relative_to(root) for root in roots):
            files.add(path.resolve())
    keys = ("VK_LOADER_DRIVERS_SELECT", "VK_INSTANCE_LAYERS", "VK_LAYER_VALIDATE_SYNC",
            "AZURERENDER_RESOURCE_ROOT", "AZURERENDER_RECORDING_MODE", "DOTNET_ROOT")
    return dict(plan=plan, settings=json.loads(json.dumps(settings)), cwd=str(Path.cwd()), interpreter=sys.executable,
                environment={k: os.getenv(k) for k in keys},
                sources={str(p): digest(p) for p in sorted(files)})


def evidence(root, inputs, command, diagnostics):
    files = [root / "player.log", root / "frames/capture_manifest.json", root / "frames/gpu_capabilities.json"]
    if "--runtime-report" in command:
        files.append(root / "runtime.json")
    if diagnostics:
        files.append(root / "captures/azureplayer.log.jsonl")
    if "--capture-frames" in command:
        count = int(command[command.index("--capture-frames") + 1])
        if sorted(p.name for p in (root / "frames").glob("frame_*.png")) != [f"frame_{i:06}.png" for i in range(count)]:
            raise ValueError("Capture frame set differs")
    if not all(p.is_file() for p in files) or not any((root / "frames").glob("frame_*.png")):
        raise ValueError("Capture evidence is incomplete")
    files.extend((root / "frames").rglob("*"))
    for name, expected in inputs.items():
        path = (root / name).resolve()
        if not path.is_relative_to(root.resolve()) or digest(path) != expected:
            raise ValueError("Capture input changed: " + name)
        files.append(path)
    return {p.relative_to(root).as_posix(): digest(p) for p in files if p.is_file()}


class CapturePrefix:
    def __init__(self, player, script, plan, settings, count=0):
        self.count = count
        self.diagnostics = settings.get('diagnostics', False)
        self.rows = {}
        self.path = None
        self.plan = plan
        self.prefix = []
        request = os.getenv("AZURE_CAPTURE_PREFIX")
        pin = os.getenv("AZURE_CAPTURE_PREFIX_SHA256")
        self.enabled = bool(count or request or pin)
        if not self.enabled:
            return
        if type(count) is not int:
            raise ValueError("A capture count must be an integer")
        if not player:
            raise ValueError("Capture segments require a live Player")
        if len(plan) != len(set(plan)) or any(Path(n).name != n or n in (".", "..") for n in plan):
            raise ValueError("Capture plan requires unique, local names")
        self.args = (player, script, plan, settings)
        self.inputs = state(*self.args)
        if count and not 0 < count < len(plan):
            raise ValueError("A prefix must leave work for the final invocation")
        if count and not request and not pin:
            return
        if not request or not pin:
            raise ValueError("A pinned prefix requires the manifest and its SHA-256")
        self.path = Path(request).resolve()
        self.pin = pin
        data = self.path.read_bytes()
        if hashlib.sha256(data).hexdigest() != pin:
            raise ValueError("Capture prefix SHA-256 differs")
        record = json.loads(data)
        if record["inputs"] != self.inputs:
            raise ValueError("Capture plan, launch environment or executable inputs changed")
        rows = record["prefix"]
        if not 0 < len(rows) < len(plan) or [row["name"] for row in rows] != plan[:len(rows)]:
            raise ValueError("Capture prefix has gaps, extras or a different order")
        if count and count <= len(rows):
            raise ValueError("Every additional slice must capture new cases")
        self.rows = {row["name"]: row for row in rows}
        for name, row in self.rows.items():
            folder = Path(row["root"])
            if not folder.is_absolute() or folder.resolve().name != name or not folder.is_dir():
                raise ValueError("Invalid prefix evidence location")

    def folder(self, name, local):
        return Path(self.rows[name]["root"]) if name in self.rows else local

    def load(self, name, command):
        row = self.rows[name]
        root = self.folder(name, None)
        if row["command"] != command or row["exitCode"] != 0:
            raise ValueError("Capture command or exit code changed: " + name)
        if evidence(root, row["inputSha256"], command, self.diagnostics) != row["artifacts"]:
            raise ValueError("Capture inputs or frames changed: " + name)
        return row

    def collect(self, name, root, command, inputs, exit_code, definition=None):
        if self.count:
            if exit_code != 0 or name != self.plan[len(self.prefix)]:
                raise ValueError("Capture did not complete in plan order: " + name)
            if name in self.rows:
                self.prefix.append(self.load(name, command))
            else:
                self.prefix.append(dict(name=name, root=str(root.resolve()), command=command, inputSha256=inputs,
                                        definition=definition, exitCode=exit_code, artifacts=evidence(root, inputs, command, self.diagnostics)))

    def finish(self, root, observed):
        if not self.enabled:
            return
        if self.inputs != state(*self.args):
            raise ValueError("Source, binary, shader or launch state drift")
        if self.path is not None and digest(self.path) != self.pin:
            raise ValueError("Predecessor manifest changed")
        if self.count:
            if len(self.prefix) != self.count or observed != self.plan[:self.count]:
                raise ValueError("Partial capture count differs")
            target = root / "prefix.json"
            with target.open("x", encoding="utf8") as stream:
                json.dump(dict(inputs=self.inputs, prefix=self.prefix, parent=getattr(self, "pin", None)), stream, indent=2)
            print("Captured prefix only", len(self.prefix), digest(target), flush=True)
        else:
            if observed != self.plan or digest(self.path) != self.pin:
                raise ValueError("Full capture set or prefix integrity differs")
            for name, row in self.rows.items():
                self.load(name, row["command"])
