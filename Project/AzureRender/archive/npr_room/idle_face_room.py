"""Bind the source Facial and Talk layers to the ordinary room response rotation."""
import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile

from tools.npr_room.birthday_story_room import EXAMPLES
from tools.npr_room.build_story_signal_room import load
from tools.npr_room.build_voice_room import voice_line_config
from tools.npr_room.catalog_storage import publish_directory
from tools.npr_room.opening_face_layers import compile_face_program, source_program
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_achievement_events import section
from tools.npr_room.room_geometry import copy_room_asset
from tools.npr_room.story_chapters import lua_value
from tools.npr_room.story_face_probe import collect_sources


def stage(source, graph, inventory, room, inspector, output):
    if output.exists() or output.resolve().is_relative_to(room.resolve()):
        raise ValueError("Expected a fresh independent room")
    voice = load(room / "voice-receipt.json")
    langs = load(room / "language-receipt.json")
    controller = load(graph)
    if (digest(source / controller["source"]) != controller["sourceSHA256"]
            or not digest(inventory) == langs["storySHA256"] == voice["storySHA256"]):
        raise ValueError("Different source controller or room story inventory")
    story = load(inventory)
    rows = voice["responses"]
    if len(rows) != 23 or len({row["group"] for row in rows}) != 23:
        raise ValueError("Expected the ordinary click sequence")
    media = {entry["guid"]: entry for entry in voice["media"]}
    numbers = {0}
    for row in rows:
        source_row, = story["commandsByGroup"][row["group"]]
        original = story["commands"][source_row]
        if (source_row != row.get("sourceRow", source_row) or original["LocalizationID"] != row["localization"]
                or int(original["FacialMotion"]) != row["faceMotion"] or (original["Arg3"] == "0") != row["moveMouth"]):
            raise ValueError(f"Unexpected original face command: {source_row}")
        clip = media[row["audioGuid"]]
        if (clip["asset"] != row["asset"] or digest(room / "assets" / row["asset"]) != clip["sha256"]
                or digest(source / clip["source"]) != clip["sha256"]):
            raise ValueError(f"Room audio differs from the original source: {source_row}")
        if row["faceMotion"] >= 0:
            numbers.add(row["faceMotion"])
    assets, routes = collect_sources(source, controller, numbers, ("Facial", "Talk"))
    origins = {"assets": assets, "facialRoutes": {str(k): v for k, v in routes.items()}}
    with tempfile.TemporaryDirectory(dir=output.parent) as root:
        root = Path(root)
        mesh = room / "assets/heroine/face.glb"
        skeleton = root / "skeleton.json"
        subprocess.run([str(inspector.resolve(strict=True)), "--inspect", str(mesh.resolve(strict=True)),
                        str(skeleton.resolve())], cwd=root, check=True)
        targets, config = compile_face_program(source, origins, controller, mesh, skeleton)
        program = (room / "assets/pomodoro.lua").read_text(encoding="utf-8")
        languages = sorted(langs["languages"], key=langs["languages"].get)
        for row in rows:
            old = voice_line_config(row, languages)
            if program.count(old) != 1:
                raise ValueError(f"Expected one room binding for {row['group']}")
            new = old[:-1] + f', faceMotion={row["faceMotion"]}, moveMouth={str(row["moveMouth"]).lower()}' + "}"
            program = program.replace(old, new)
        if "local idle_face_tracks =" in program:
            raise ValueError("Room already contains the idle face bindings")
        face = "" if "function new_story_face(" in program else source_program()
        driver = (EXAMPLES / "room-voice.lua").read_text(encoding="utf-8")
        program = section(program, "function new_room_voice(", "function new_work_choice(",
                          "\n".join((face, "local idle_face_tracks = " + lua_value(config), driver)))
        old_call = '        roomVoice = new_room_voice(translate, function(line) return timerVoice:playLine(line, "idle") end)'
        timer = (EXAMPLES / "pomodoro.lua").read_text(encoding="utf-8")
        start = timer.index("        local idleFace =")
        if program.count(old_call) != 1:
            raise ValueError("Expected the normal timer voice integration")
        program = program.replace(old_call, timer[start:timer.index("\n    end", start)])
        project = root / "room"
        shutil.copytree(room / "assets", project / "assets", copy_function=copy_room_asset, ignore=shutil.ignore_patterns(".azure"))
        for item in (room / "project.azureproject", *room.glob("*-receipt.json")):
            shutil.copyfile(item, project / item.name)
        (project / "assets/pomodoro.lua").write_text(program, encoding="utf-8", newline="\n")
        write(project / "idle-face-receipt.json", dict(storySHA256=digest(inventory), graphSHA256=digest(graph),
              faceSHA256=digest(mesh), inspectorSHA256=digest(inspector), skeleton=load(skeleton)["skeletonFingerprint"],
              original=origins, targets=targets, program=config))
        publish_directory(project, output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "graph", "inventory", "room", "inspector", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    stage(**vars(parser.parse_args()))
