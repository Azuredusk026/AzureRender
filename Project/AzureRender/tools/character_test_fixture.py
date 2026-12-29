"""Copy checked-in assets to isolated editor and Player fixtures."""
import json
from pathlib import Path
import shutil


COURTYARD_FRAMES = 430


def read(path):
    return json.loads(path.read_bytes())


def copy_asset_fixture(source, output):
    """Keep the test project independent of local imports and editor caches."""
    source = Path(source)
    output = Path(output)
    output.mkdir(parents=True, exist_ok=False)
    shutil.copytree(source / "assets", output / "assets",
                    ignore=shutil.ignore_patterns(".azure", "*.azmeta"))
    project = json.loads((source / "project.azureproject").read_bytes())
    project["mounts"] = [{"name": "assets", "path": "assets"}]
    (output / "project.azureproject").write_text(
        json.dumps(project, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    return project


def copy_courtyard_fixture(output):
    source = Path(__file__).resolve().parents[1] / "assets_public/third_person/game"
    copy_asset_fixture(source, output)
