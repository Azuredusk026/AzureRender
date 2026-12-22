"""Exercise the shipped two-level Lua gameplay sample in a real Vulkan Player."""
import json
import pathlib
import shutil
import subprocess
import sys
import tempfile

exe = pathlib.Path(sys.argv[1]).resolve()
sample = pathlib.Path(sys.argv[2]).resolve()
with tempfile.TemporaryDirectory() as directory:
    root = pathlib.Path(directory)
    project = root / "game"
    shutil.copytree(sample, project)
    player = project / "assets/player.lua"
    # Both levels read the same package. Mutating the first level's data must
    # leave the next instance's automatic traversal intact.
    directive = "local autoplay = false"
    entry = player.read_text()
    assert entry.count(directive) == 1
    player.write_text(entry.replace(directive, """local autoplay = datasets.route.autoplay
assert(autoplay == true and datasets.route.labels[2] == 'destination')
datasets.route.autoplay = false"""))
    (project / "assets/route.azluadata").write_text(json.dumps({
        "schemaVersion": 1, "value": {"autoplay": True, "labels": ["courtyard", "destination"]}}))
    (project / "assets/route.azlualibs").write_text(json.dumps({
        "schemaVersion": 2, "libraries": [], "tables": [{"name": "route", "asset": "assets:/route.azluadata"}]}))
    (project / "assets/fault.lua").write_text("function update(dt) error('isolated player failure') end")
    for name in ["courtyard", "destination"]:
        path = project / f"assets/{name}.azurelevel"
        level = json.loads(path.read_text())
        hero, = [node for node in level["nodes"] if node["id"] == "hero"]
        script = hero["components"]["azure.script"]
        assert script["data"]["asset"] == "assets:/player.lua"
        script["version"] = 2
        script["data"]["librarySet"] = "assets:/route.azlualibs"
        level["nodes"].append({"id": "fault", "components": {"azure.script": {
            "type": "azure.script", "version": 1, "data": {"asset": "assets:/fault.lua"}}}})
        path.write_text(json.dumps(level))
    report = root / "report.json"
    result = subprocess.run([
        str(exe), "--project", str(project / "project.azureproject"),
        "--smoke-frames", "180", "--fixed-frame-step", "--runtime-report", str(report)
    ], cwd=root, capture_output=True, text=True, timeout=90)
    assert result.returncode == 0, result.stdout + result.stderr
    data = json.loads(report.read_text())
    hero = next(node for node in data["nodes"] if node["id"] == "hero")
    assert data["scene"] == "destination" and data["levelRevision"] == 2, data
    assert data["fixedSteps"] == 179 and hero["translation"][0] > 5 and 0.8 < hero["translation"][1] < 1.2, data
    assert data["activeScripts"] == 1 and any("isolated player failure" in error for error in data["scriptErrors"]), data
    assert "VUID-" not in result.stderr and "Allocator after unload: buffers=0 images=0" in result.stdout
    print(json.dumps(data))
    print("Vulkan Player Lua motion, trigger, level switch, continued play and error isolation passed")
