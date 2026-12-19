"""Materialize self-contained Manny projects without modifying the CI input scenes."""
from hashlib import sha256
import json
from pathlib import Path
import shutil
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
        if not path.is_file() or ".azure" in path.parts or path.suffix == ".azmeta":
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


def install_local(sample, prepared):
    """Activate an entire validated tree. Preserve user edits and existing project UUIDs."""
    origin = SAMPLES[sample]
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


def installed(name):
    return (SAMPLES[name] / MOUNT / "manny.glb").is_file()


def copy_example(name, output):
    """Create a fresh editor project from a locally imported example."""
    source = SAMPLES[name] / Path(MOUNT).parent
    if not (source / "assets/manny.glb").is_file():
        raise FileNotFoundError("Import the UE mannequin with tools/mannequin/prepare.py first")
    output = Path(output).resolve()
    if output.exists() and any(output.iterdir()):
        raise FileExistsError("Choose an empty project folder")
    if output.is_relative_to(source.resolve()):
        raise ValueError("Choose an output outside the template")
    shutil.copytree(source, output, dirs_exist_ok=True,
                    ignore=shutil.ignore_patterns(".azure", "*.azmeta", "source-hashes.json"))
    doc = output / "project.azureproject"
    write(doc, dict(json.loads(doc.read_bytes()), id=str(uuid.uuid4())))
    return output
