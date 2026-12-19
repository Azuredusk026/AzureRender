"""Create the fixed reference rig in an isolated test project."""
import json
from pathlib import Path
import shutil


def copy_courtyard_fixture(output):
    source = Path(__file__).resolve().parents[1] / "assets_public/third_person/game"
    output = Path(output)
    output.mkdir(parents=True, exist_ok=False)
    shutil.copytree(source / "assets", output / "assets",
                    ignore=shutil.ignore_patterns(".azure", "*.azmeta"))
    project = json.loads((source / "project.azureproject").read_bytes())
    project["mounts"] = [{"name": "assets", "path": "assets"}]
    (output / "project.azureproject").write_text(
        json.dumps(project, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
