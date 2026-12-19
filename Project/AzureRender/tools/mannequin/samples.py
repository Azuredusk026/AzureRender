"""Materialize self-contained Manny projects without modifying the CI input scenes."""
from hashlib import sha256
import json
from pathlib import Path
import shutil
import tempfile
import uuid

ROOT = Path(__file__).resolve().parents[2]
SAMPLES = {"SkySteps": ROOT / "assets_public/platformer",
           "Exploration": ROOT / "assets_public/exploration",
           "Courtyard": ROOT / "assets_public/third_person/game"}
WORKSHOP = ROOT / "projects/Core3CShowcase"
MOUNT = ".azure/manny/assets"
REMOVED = {"CHARACTER-LICENSE.txt", "hero.gltf", "guide.gltf", "locomotion.json"}
IDLE = {"schemaVersion": 1, "initial": "gait",
        "states": [{"name": "gait", "clip": 0, "loop": True}], "transitions": []}


def write(path, data):
    path.write_bytes((json.dumps(data, indent=2, ensure_ascii=False) + "\n").encode())


def rewrite(doc):
    avatars = set()
    for resource in doc.get("resources", []):
        uri = resource.get("asset", "")
        if uri.endswith(("/hero.gltf", "/guide.gltf")):
            resource["asset"] = ("assets:/manny-guide.glb" if uri.endswith("/guide.gltf")
                                 else "assets:/manny.glb")
            avatars.add(resource["id"])
    for node in doc.get("nodes", []):
        if node.get("resourceId") not in avatars:
            continue
        parts = node["components"]
        transform = parts["azure.transform"]["data"]
        anim = parts["azure.animator"]
        anim["version"] = 4
        anim["data"].update(asset="assets:/manny.json", state="gait")
        if "azure.character" in parts:
            transform["rotation"] = [0, 180, 0]
            actor = parts["azure.character"]
            actor["version"] = 4
            # The movement blackboard supplies speed, grounded and jump phase to v6.
            actor["data"].update(forwardYaw=0, inertialMovement=True, airControl=1,
                                 airBraking=1, reversalRatio=1, turnSpeed=720)
            anim["data"].update(locomotion=True, referenceSpeed=2.25, crossfade=.12)
        else:
            anim["data"]["asset"] = "assets:/idle.json"
            if "azure.interactable" in parts:
                transform.update(translation=[1.15, 0, -1.1], rotation=[0, -35, 0])
    return doc


def files(directory):
    return {p.relative_to(directory).as_posix(): sha256(p.read_bytes()).hexdigest()
            for p in sorted(directory.rglob("*")) if p.is_file() and p.suffix != ".azmeta"}


def prepare_assets(source, model, destination):
    destination.mkdir(parents=True, exist_ok=False)
    has_guide = False
    for path in sorted(source.rglob("*")):
        if not path.is_file() or ".azure" in path.relative_to(source).parts or path.suffix == ".azmeta":
            continue
        if path.name in REMOVED:
            has_guide |= path.name == "guide.gltf"
            continue
        target = destination / path.relative_to(source)
        target.parent.mkdir(parents=True, exist_ok=True)
        if path.suffix in (".azurelevel", ".azureprefab"):
            write(target, rewrite(json.loads(path.read_bytes())))
        else:
            shutil.copyfile(path, target)
    for name in ("manny.glb", "manny.json"):
        shutil.copyfile(model / name, destination / name)
    if has_guide:
        shutil.copyfile(model / "manny-guide.glb", destination / "manny-guide.glb")
        write(destination / "idle.json", IDLE)


def project(source, model, destination):
    if destination.exists() and any(destination.iterdir()):
        raise FileExistsError(f"Choose an empty output directory: {destination}")
    doc = json.loads((source / "project.azureproject").read_bytes())
    doc["mounts"] = [{"name": "assets", "path": "assets"}]
    prepare_assets(source / "assets", model, destination / "assets")
    for info in source.glob("*-DESIGN.json"):
        shutil.copyfile(info, destination / info.name)
    write(destination / "project.azureproject", doc)
    (destination / ".gitignore").write_text("/.azure/\n/assets/manny*.glb*\n", encoding="utf8")
    write(destination / "source-hashes.json", files(destination / "assets"))


def install_local(sample, prepared, *, origin=None):
    """Activate an entire validated tree. Preserve user edits and existing project UUIDs."""
    origin = SAMPLES[sample] if origin is None else Path(origin).resolve()
    root = origin / Path(MOUNT).parent
    if not root.resolve().is_relative_to(origin.resolve()):
        raise ValueError(f"Invalid local mount {root}")
    expected = files(prepared / "assets")
    if root.exists():
        current = files(root / "assets")
        if current == expected:
            return
        if json.loads((root / "source-hashes.json").read_bytes()) != current:
            raise ValueError(f"Local edits detected in {root}. Preserve them before refreshing.")
    root.parent.mkdir(exist_ok=True)
    # Both trees are on the same volume, inside this checkout. Keep a reversible
    # backup in the managed run until the complete new tree is in place.
    backup = prepared.parent / (sample + "-previous")
    if root.exists():
        root.rename(backup)
    try:
        prepared.rename(root)
    except OSError:
        if backup.exists():
            backup.rename(root)
        raise


def require_import(name):
    """Keep creation, editing and packaging on the same imported project."""
    project = SAMPLES[name] / Path(MOUNT).parent
    files = ["project.azureproject", "assets/manny.glb", "assets/manny.json"]
    if name in ("Exploration", "Courtyard"):
        files.extend(["assets/manny-guide.glb", "assets/idle.json"])
    for filename in files:
        if not (project / filename).is_file():
            raise FileNotFoundError(
                f"{name}: missing {filename}. Import UE5 Manny with tools/mannequin/prepare.py --install first."
            )
    return project


def activate_generated(name, output):
    """Bind generated level data to the installed model without exporting it as CC0."""
    model = require_import(name) / "assets"
    output = Path(output).resolve()
    cache = output / ".azure"
    if not cache.resolve().is_relative_to(output):
        raise ValueError(f"Invalid project cache: {cache}")
    cache.mkdir(exist_ok=True)
    descriptor = output / "project.azureproject"
    doc = json.loads(descriptor.read_bytes())
    doc["mounts"] = [{"name": "assets", "path": MOUNT}]
    # A missing import must not cause a generated project to mount the test rig.
    write(descriptor, doc)
    with tempfile.TemporaryDirectory(prefix="assemble-", dir=cache) as temp:
        prepared = Path(temp) / name
        project(output, model, prepared)
        install_local(name, prepared, origin=output)


def copy_example(name, output, *, include_level_metadata=True):
    """Create a fresh editor project from a locally imported example."""
    source = require_import(name)
    output = Path(output).resolve()
    if output.exists() and any(output.iterdir()):
        raise FileExistsError("Choose an empty project folder")
    if output.is_relative_to(source.resolve()):
        raise ValueError("Choose an output outside the template")
    excluded = [".azure", "*.azmeta", "source-hashes.json"]
    if not include_level_metadata:
        excluded += ["*-DESIGN.json", "QUALITY.json"]
    shutil.copytree(source, output, dirs_exist_ok=True, ignore=shutil.ignore_patterns(*excluded))
    quality = SAMPLES[name] / "QUALITY.json"
    if include_level_metadata and quality.is_file():
        shutil.copyfile(quality, output / quality.name)
    doc = output / "project.azureproject"
    write(doc, dict(json.loads(doc.read_bytes()), id=str(uuid.uuid4())))
    return output
