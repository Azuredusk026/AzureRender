"""Refresh the normal timer and work-choice controls of an assembled room."""
import argparse
from pathlib import Path
import re
import shutil
import tempfile

from tools.npr_room.catalog_storage import publish_directory
from tools.npr_room.room_geometry import copy_room_asset
from tools.npr_room.room_achievement_events import restore_on_update


def bind(program, choice):
    pattern = r"^function new_work_choice\([^\n]*\).*?^end$"
    program, count = re.subn(pattern, lambda _: choice, program, flags=re.MULTILINE | re.DOTALL)
    if count != 1:
        raise ValueError("Expected the existing work choice controller")
    enable = "if workChoice then workChoice:enable() end"
    reset = "if workChoice then workChoice:resetWindow() end"
    on_pause = ('phase = paused and "break" or "work"\n'
                '            if workChoice then\n'
                '                if paused then workChoice:enable() else workChoice:resetWindow() end\n'
                '            end')
    phase_gate = r'(workChoice:step\(dt, (?:not \w+ and )*)phase (?:== "idle"|~= "work")'
    program, gates = re.subn(phase_gate, r'\1phase ~= "work"', program)
    if gates != 1:
        raise ValueError("Expected one timer phase gate for work conversation")
    changes = [
        ("function shutdown()\n    if countupMode",
         "function shutdown()\n    if workChoice then workChoice:flush() end\n    if countupMode"),
        ('countupMode and phase == "work" and countupElapsed >= 1',
         'countupMode and phase ~= "idle" and countupElapsed >= 1'),
    ]
    for start, following, indent, inserted in (
        ('phase = "break"', "remaining = settings[2] * 60", 8, enable),
        ('phase = "work"', "round = round + 1", 8, reset),
        ('phase = "work"', 'setHeroineState("report")', 12, reset),
        ('phase = "work"', "round = 1", 12, reset),
        ("paused = not paused", "countupSinceSave = 0", 12, on_pause),
    ):
        newline = "\n" + " " * indent
        changes.append((start + newline + following, newline.join((start, inserted, following))))
    for before, after in changes:
        if program.count(after) == 1 and before not in program:
            continue
        if program.count(before) != 1 or after in program:
            raise ValueError(f"Expected one timer phase control: {before}")
        program = program.replace(before, after)
    return program


def stage(room, output):
    room = room.resolve(strict=True)
    if output.exists() or output.resolve().is_relative_to(room):
        raise ValueError("Expected a fresh destination outside the input")
    example = Path(__file__).resolve().parents[2] / "examples/npr-room/assets"
    program = (room / "assets/pomodoro.lua").read_text(encoding="utf-8")
    choice = (example / "work-choice.lua").read_text(encoding="utf-8").rstrip()
    program = restore_on_update(bind(program, choice))
    if "function new_room_achievements(" not in program:
        program = (example / "room-achievements.lua").read_text(encoding="utf-8") + "\n" + program
    with tempfile.TemporaryDirectory(prefix="work-choice-phase-", dir=output.parent) as parent:
        project = Path(parent) / "project"
        shutil.copytree(room / "assets", project / "assets", copy_function=copy_room_asset,
                        ignore=shutil.ignore_patterns(".azure"))
        for file in (room / "project.azureproject", *room.glob("*-receipt.json")):
            shutil.copyfile(file, project / file.name)
        (project / "assets/pomodoro.lua").write_text(program, encoding="utf-8", newline="\n")
        publish_directory(project, output)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for name in ("room", "output"):
        cli.add_argument("--" + name, type=Path, required=True)
    args = cli.parse_args()
    stage(args.room, args.output)
