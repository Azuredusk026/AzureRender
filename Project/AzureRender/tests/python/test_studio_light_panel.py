"""在独立工程中回放真实面板输入，验证预览、单步撤销和关卡持久化。"""
import json
from pathlib import Path
import sys
import tempfile

from test_editor_workspace import create, launch


def click(frame, target, dx=0):
    return dict(frame=frame, action="click", target=target, offset=[dx, 0])


def check_panel(editor, root):
    project = root / "game"
    create(project)
    level = project / "assets/exploration.azurelevel"
    actions = [
        click(10, "menu.View"), click(15, "panel.environment"),
        click(23, "environment.library"), click(31, "environment.filter.interior"),
        click(40, "environment.asset.pine_attic"), click(60, "environment.probes"),
        click(68, "environment.skyIntensity", -20),
        click(74, "environment.backgroundBlur"),
    ]
    for frame, dx in enumerate((-30, -30, -13, 2, 17, 41, 41), 81):
        actions.append(dict(frame=frame, action="mouse", target="environment.preview",
                            offset=[dx, 0], down=82 <= frame <= 86))
    actions.extend([dict(frame=93, action="key", key="Z", down=True, ctrl=True),
                    dict(frame=94, action="key", key="Z", down=False, ctrl=False)])
    # Include a small movement below the drag threshold. The final angle is
    # relative to the press, including the first few pixels of movement.
    for frame, dx in enumerate((-30, -30, -27, -17, 2, 20, 20), 101):
        actions.append(dict(frame=frame, action="mouse", target="environment.preview",
                            offset=[dx, 0], down=102 <= frame <= 106))
    actions.append(click(112, "save"))
    size = (1920, 1080)
    data = launch(editor, root, "pick", size, 1.25, actions, capture=False)
    frames = {entry["frame"]: entry for entry in data["history"]}
    assert frames[90]["undoCount"] == frames[79]["undoCount"] + 1, "Preview drag must merge"
    assert frames[98]["undoCount"] == frames[79]["undoCount"], "Undo preview drag"
    saved = json.loads(level.read_bytes())["renderSettings"]
    world = saved["worldEnvironment"]
    assert world["studioLight"] == "pine_attic" and saved["skyMode"] == 1
    assert 0 < saved["skyIntensity"] < 1
    width = data["widgets"]["environment.preview"][2]
    angle = -50 * (480 * 360 / 1024) / width
    assert abs(saved["skyRotation"] - angle) < .05, (saved["skyRotation"], angle)
    assert .46 < world["backgroundBlur"] < .54
    expected = {"library", "preview", "probes", "skyIntensity", "skyRotation", "backgroundBlur",
                "backgroundExposure", "backgroundOpacity", "mode", "rendering"}
    restored = launch(editor, root, "restore", size, 1.25, config=root / "pick/config", capture=False)
    panel = restored["panels"]["environment"]
    assert panel["open"] and panel["docked"]
    assert all("environment." + name in restored["widgets"] for name in expected)
    assert not restored["dirty"]
    log = (root / "restore/stdout.log").read_text(encoding="utf-8")
    assert "pine_attic.exr" in log, "Reopened viewport must load the chosen image"
    # Exercise the compact dock as a separate workspace to keep the saved
    # large-screen layout intact. Every tile and the footer must be reachable.
    small_config = root / "small-config"
    small_config.mkdir()
    arrangement = {"version": restored["version"], "preset": "custom",
                   "panels": {key: key in {"viewport", "environment"} for key in restored["panels"]}}
    (small_config / "workspace.json").write_text(json.dumps(arrangement), encoding="utf-8")
    compact = launch(editor, root, "compact", (1280, 720), 1.5, [click(12, "environment.library")],
                     config=small_config, capture=False)
    widgets = compact["widgets"]
    tiles = [key for key in widgets if key.startswith("environment.asset.")]
    assert compact["panels"]["environment"]["docked"]
    assert compact["panels"]["environment"]["scrollMax"] == [0, 0]
    assert len(tiles) == 18
    for key in [*tiles, "environment.default"]:
        x, y, w, h = widgets[key]
        assert x >= 0 and y >= 0 and x + w <= 1280 and y + h <= 720, (key, widgets[key])
    assert not compact["dirty"]
    rendering = launch(editor, root, "rendering", size, 1.25, [click(12, "environment.rendering")],
                       config=root / "pick/config", capture=False)
    assert rendering["panels"]["settings"]["open"] and "settings.category" in rendering["widgets"]
    assert "settings.search" not in rendering["widgets"], "Scene settings must open on rendering"
    assert not rendering["dirty"]


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="studio-light-ui-") as folder:
        check_panel(Path(sys.argv[1]).resolve(), Path(folder))
