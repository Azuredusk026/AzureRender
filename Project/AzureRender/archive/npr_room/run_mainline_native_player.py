"""Run native bridge segments and the representative original Player routes."""

import argparse
import json
from pathlib import Path
import shutil

from tools.npr_room.bridge_mainline_player import bridge_phase
from tools.npr_room.reference_inventory import digest
from tools.npr_room.test_mainline_timer_player import save_report
from tools.npr_room.verify_native_mainline import cold_track, native_chapter


def checkpoint(profile, output, group):
    shutil.copytree(profile, output)
    snapshots = {}
    for name in ("room-unlocks", "work-calendar", "countup-session", "timer-mode"):
        source, = profile.glob(f"project-*/save-{name}.json")
        saved = output / source.relative_to(profile)
        assert saved.stat().st_nlink == 1 and digest(source) == digest(saved)
        snapshots[name] = digest(saved)
    payload, = output.glob("project-*/save-room-unlocks.json")
    assert json.loads(payload.read_bytes())["payload"][1][-1] == group
    save_report(output.parent / (output.name + ".json"), {"group": group, "slotSHA256": snapshots})


def run(directory, phase):
    player = directory / "runtime/bin/AzurePlayer.exe"
    room = directory / "room/project.azureproject"
    observed = directory / "room-observed/project.azureproject"
    bridge = directory / "room-bridge/project.azureproject"
    resources = directory / "resources"
    profile = directory / "profile"
    chapters = json.loads((directory / "chapters.json").read_bytes())["chapters"]
    if phase == "first":
        bridge_phase(player, room, bridge, resources, profile, chapters, "main_12", "twelve",
                     directory / "bridge-twelve")
        checkpoint(profile, directory / "checkpoint-main12", "main_12")
        native_chapter(player, observed, resources, profile, chapters, "main_13", directory / "main13")
        bridge_phase(player, room, bridge, resources, profile, chapters, "main_13", "fourteen-gate",
                     directory / "bridge-fourteen-gate")
        native_chapter(player, observed, resources, profile, chapters, "main_14", directory / "main14")
        checkpoint(profile, directory / "checkpoint-main14", "main_14")
    elif phase == "middle":
        bridge_phase(player, room, bridge, resources, profile, chapters, "main_28", "twenty-eight",
                     directory / "bridge-twenty-eight")
        native_chapter(player, observed, resources, profile, chapters, "main_29", directory / "main29")
        bridge_phase(player, room, bridge, resources, profile, chapters, "main_31", "thirty-one",
                     directory / "bridge-thirty-one")
        checkpoint(profile, directory / "checkpoint-main31", "main_31")
    elif phase in ("final", "cold"):
        if phase == "final":
            native_chapter(player, observed, resources, profile, chapters, "main_32", directory / "main32")
        cold_output = "cold-unlocked-music" if phase == "final" else "cold-unlocked-music-retry"
        cold_track(player, room, resources, profile, directory / cold_output)
        checkpoint(profile, directory / "checkpoint-main32", "main_32")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--managed", type=Path, required=True)
    parser.add_argument("--phase", choices=("first", "middle", "final", "cold"), required=True)
    args = parser.parse_args()
    run(args.managed.resolve(), args.phase)
