"""Exercise the shipped two-level Lua gameplay sample in a real Vulkan Player."""
import json
import pathlib
import shutil
import subprocess
import sys
import tempfile


def main():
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

        # Only the temporary project gets this long list. Scrolling must leave the
        # character on the ground until a separate click actually dispatches jump.
        hud = project / "assets/hud.rml"
        document = hud.read_text()
        hud.write_text(document.replace("</style>", """
        #list { position: absolute; left: 20dp; top: 170dp; width: 160dp; height: 72dp;
                overflow-x: hidden; overflow-y: auto; }
        #list scrollbarvertical { width: 8dp; }
        #space { display: block; height: 900dp; }
        </style>""").replace("</body>", """
        <div id="list"><div id="space">Controls</div>
            <button id="jump" data-action="jump"><span>Jump</span></button>
        </div></body>"""))
        actions = root / "input.json"
        receipt = root / "validation.json"
        # Pin the project calendar across leap midnight. A Lua action and a host
        # observation must see the same date without suppressing physics steps.
        marker = 'self:move(x, z, self:pressed("jump"))'
        code = player.read_text()
        assert code.count(marker) == 1
        player.write_text(code.replace(marker, """local jump = self:pressed("jump")
    if jump then assert(self:local_datetime() == "20240301000000") end
    self:move(x, z, jump)"""))

        def pin(stamp):
            return {"op": "input", "domain": "game-calendar", "event": {"action": "pin", "localDateTime": stamp}}

        calendar = {"op": "query", "name": "game.calendar"}
        steps = [
            pin("20240229235959"),
            {"op": "wait-frames", "frames": 8},
            calendar,
            {"op": "input", "domain": "game-ui", "event": {"action": "scroll-into-view", "target": "jump"}},
            {"op": "wait-frames", "frames": 2},
            {"op": "query", "name": "game.state"},
            pin("20240301000000"),
            {"op": "input", "domain": "game-ui", "event": {"action": "click", "target": "jump"}},
            {"op": "wait-frames", "frames": 7},
            {"op": "query", "name": "game.state"},
            calendar,
            {"op": "input", "domain": "game-calendar", "event": {"action": "system"}},
            calendar,
        ]
        actions.write_text(json.dumps({"schemaVersion": 1, "steps": steps}))
        result = subprocess.run([
            str(exe), "--project", str(project / "project.azureproject"), "--headless", "--game-ui-scale", "1",
            "--smoke-frames", "1", "--fixed-frame-step", "--runtime-report", str(report),
            "--validation-script", str(actions), "--validation-report", str(receipt)
        ], cwd=root, capture_output=True, text=True, timeout=90)
        assert result.returncode == 0, result.stdout + result.stderr
        validation = json.loads(receipt.read_text())
        assert validation["passed"] and len(validation["steps"]) == len(steps), validation
        values = [row["value"] for row in validation["steps"]]
        assert json.loads(values[2]) == {"localDateTime": "20240229235959", "pinned": True}
        assert json.loads(values[10]) == {"localDateTime": "20240301000000", "pinned": True}
        assert json.loads(values[12])["pinned"] is False
        revealed = values[3]
        assert revealed["target"] == "jump" and 170 <= revealed["bounds"][1] < 242, revealed
        assert values[7] == {"domain": "game-ui", "clicked": "jump"}
        before, after = [next(row for row in json.loads(values[index])["characters"]
                              if row["node"] == "hero") for index in (5, 9)]
        assert before["grounded"] and not after["grounded"], (before, after)
        assert after["position"][1] > before["position"][1] + .15, (before, after)
        assert "VUID-" not in result.stderr and "Allocator after unload: buffers=0 images=0" in result.stdout
        print("Vulkan Player scrolled to a nested control and triggered a jump")


if __name__ == "__main__":
    main()
