"""Check opt-in physics against a neutral project using the standalone Player."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def component(name, **data):
    return {"type": name, "version": 1, "data": data}


def verify(player, root):
    project = root / "game"
    subprocess.run([player, "--create-project", project], check=True, capture_output=True)
    entry = project / "project.azureproject"
    config = json.loads(entry.read_bytes())
    assert config["runtime"]["systems"] == [], config["runtime"]
    config["startupScene"] = "assets:/physics.azurelevel"

    level = {
        "schemaVersion": 1,
        "id": "physics",
        "sceneType": "character",
        "resources": [{"id": "mesh", "asset": "engine:/assets_public/test_model.gltf"}],
        "nodes": [
            {"id": "floor", "components": {
                "azure.transform": component("azure.transform", translation=[0, -1, 0]),
                "azure.rigid-body": component("azure.rigid-body", halfExtent=[10, 1, 10]),
            }},
            {"id": "hero", "resourceId": "mesh", "components": {
                "azure.transform": component("azure.transform", translation=[0, 3, 0]),
                "azure.character": component("azure.character"),
            }},
        ],
    }
    (project / "assets/physics.azurelevel").write_text(json.dumps(level), encoding="utf-8")

    def height(label):
        entry.write_text(json.dumps(config), encoding="utf-8")
        report = root / f"{label}.json"
        result = subprocess.run(
            [player, "--project", entry, "--smoke-frames", "180", "--fixed-frame-step",
             "--runtime-report", report],
            cwd=root, capture_output=True, text=True, encoding="utf-8", errors="replace",
        )
        trace = result.stdout + result.stderr
        assert result.returncode == 0 and "VUID-" not in trace, trace
        assert "Allocator after unload: buffers=0 images=0" in result.stdout, trace
        data = json.loads(report.read_bytes())
        assert data["fixedSteps"] == 179, (label, data["fixedSteps"])
        hero = next(node for node in data["nodes"] if node["id"] == "hero")
        return hero["translation"][1]

    neutral = height("neutral")
    assert neutral == 3.0, ("empty systems moved the character", neutral)
    config["runtime"]["systems"] = [{"id": "physics", "config": {}}]
    grounded = height("physics")
    assert 0.8 < grounded < 1.2, ("character did not land on the floor", grounded)
    print(f"Player fixed steps=179, neutral height={neutral}, physics height={grounded}")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        verify(Path(sys.argv[1]).resolve(), Path(directory))
