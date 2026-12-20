"""Read-only Lua integration checks for a pinned local two-episode room preview."""

import argparse
import hashlib
import json
from pathlib import Path
import re

from .room_graphics_live import ENTRY, LEVEL, MIB, PROJECT, SCRIPT, STARTUP, TRANSITION, UI
from .room_graphics_restart import guarded_read, strict_json
from .room_parity_audit import Script, checked, require, run_lua
from .room_picture_pack import TIMER, WEATHER, check_manifest
from .room_quality_preview import RECEIPT, RUNS, deployment, preview_root


def exercise(run, digest):
    """Read the pinned script bytes, then exercise only memory-backed saves."""
    root = preview_root(run)
    folder = root / "private"
    project = folder / "p"
    require(folder.resolve(strict=True) == folder and project.resolve(strict=True) == project,
            "Redirected room preview")
    require(re.fullmatch("[0-9a-f]{64}", digest), "Invalid preview digest")
    checked(folder / RECEIPT, digest)
    receipt = strict_json(guarded_read(folder / RECEIPT, MIB))
    require(receipt["schemaVersion"] == 1 and receipt["source"] == PROJECT
            and receipt["pictureStory"] is True and receipt["pictureProgression"] is True,
            "Expected both episodes")
    installed = None if root.parent == RUNS else root
    exe, _, runtime = deployment(Path(receipt["handoff"]), receipt["digest"], receipt["marker"], installed=installed)
    checked(exe, receipt["player"])
    inventory = receipt["materialized"]
    checked(folder / "inputs.json", inventory["inputs"])
    files = strict_json(guarded_read(folder / "inputs.json", 4 * MIB))
    check_manifest({ENTRY, LEVEL, UI, SCRIPT, STARTUP, TRANSITION}, inventory["overrides"], files, True, progression=True)
    scripts = {}
    for rel in (TIMER, WEATHER):
        data = guarded_read(project / rel, 2 * MIB)
        require(hashlib.sha256(data).hexdigest() == files[rel], "Story script differs from preview receipt")
        scripts[rel] = data.decode("utf-8")
    fixtures = Path(__file__).parent

    def check(rel, name, options=""):
        body = (fixtures / ("test_room_picture_" + name + ".lua")).read_text(encoding="utf-8")
        run_lua(runtime / "lua.dll", [Script(scripts[rel] + "\n" + options + "\n" + body)])

    check(TIMER, "episode", "local testEnding = false")
    check(TIMER, "episode", "local testEnding = true")
    check(TIMER, "calendar")
    check(WEATHER, "weather")
    return dict(receipt=digest, scripts={name: files[name] for name in scripts}, episodes=2, readings=4,
                dialogueCallbacks=66, fixtureSteps=[3069, 3564], audioPlayback=False, storage="memory", renderer=False)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--run", type=Path, required=True)
    parser.add_argument("--digest", required=True)
    args = parser.parse_args()
    print(json.dumps(exercise(args.run, args.digest), indent=2))
