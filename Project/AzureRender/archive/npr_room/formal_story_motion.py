"""Mount source-verified story motion branches in a new formal Room project."""

import argparse
import json
from pathlib import Path
import re
import shutil

from tools.npr_room.build_story_room import refresh_story_module
from tools.npr_room.compile_room_body_states import native_state_id
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import META_GUID, digest
from tools.npr_room.room_ui_project import replace_once, room_copy, update_ui_receipts
from tools.npr_room.story_chapters import lua_value
from tools.npr_room.story_body_probe import CAMERA_START
from tools.npr_room.formal_story_motion_sources import index_authored_story_motions, read_animation_names
from tools.npr_room.formal_story_motion_graph import project_motion_branches, trigger_methods


HEROINE_GRAPH = "assets/heroine/humanoid-motion.json"
SOURCE_EVENT_GRAPH = "assets/heroine/humanoid-source-events.json"
HEROINE_SERVICE = "Assets/Scripts/Assembly-CSharp/Bulbul/HeroineService.cs"


def read(path):
    return json.loads(path.read_bytes())


def verified_source(root, relative, expected):
    path = (root / relative).resolve(strict=True)
    if not path.is_relative_to(root) or digest(path) != expected:
        raise ValueError(f"Source identity changed: {relative}")
    return path


def story_body_module(graph):
    start, loop = map(native_state_id, CAMERA_START[:2])
    enters_loop = any(row["from"] == start and row["to"] == loop for row in graph["timeline"])
    accepts_ending = any(row["from"] == loop and "story-motion-401" in row["signals"]
                         for row in graph["branches"])
    if not enters_loop or not accepts_ending:
        raise ValueError("The body graph must contain the authored camera entry, loop and ending signal")
    body = Path(__file__).with_name("formal_story_motion.lua").read_text(encoding="utf-8").strip()
    return "local joinedStoryCameraMotion = " + lua_value(start) + "\n" + body


def refresh_formal_story_runtime(room):
    script = room / "assets/pomodoro.lua"
    if script.stat().st_nlink != 1:
        raise ValueError("Refresh the formal story in an independently writable room")
    previous = digest(script)
    refresh_story_module(room, "reader")
    program = script.read_text(encoding="utf-8")
    boundary = (r"(?m)^(?:local joinedStoryCameraMotion = [^\n]+\n)?"
                r"local function new_joined_story_body\(select\).*?(?=^local function new_room_opening\()")
    matches = list(re.finditer(boundary, program, re.DOTALL))
    if len(matches) != 1:
        raise ValueError("The formal story requires one complete joined body module")
    match, = matches
    module = story_body_module(read(room / HEROINE_GRAPH))
    updated = program[:match.start()] + module + "\n\n" + program[match.end():]
    assert len(updated.encode("utf-8")) <= 1024 * 1024
    script.write_text(updated, encoding="utf-8", newline="\n")
    current = digest(script)
    update_ui_receipts(room, scriptSHA256=(previous, current))
    return {"inputScriptSHA256": previous, "scriptSHA256": current,
            "scriptBytes": len(updated.encode("utf-8"))}


def refresh_formal_story_project(room, output):
    with room_copy(room, output) as staged:
        for name in ("window-catalog-assembly.json", "joint-room-assembly.json"):
            if (room / name).is_file():
                shutil.copyfile(room / name, staged / name)
        result = refresh_formal_story_runtime(staged)
        assembly = staged / "joint-room-assembly.json"
        if assembly.is_file():
            manifest = read(assembly)
            manifest["scriptSHA256"] = result["scriptSHA256"]
            manifest["story"]["encodedBytes"] = result["scriptBytes"]
            write(assembly, manifest)
    return result


def project_room(room, output, source, chapters, controller_index, mounted_matrix, native_clips, metadata_room=None):
    source = source.resolve(strict=True)
    cpp_source = (source / HEROINE_SERVICE).resolve(strict=True)
    assert cpp_source.is_relative_to(source)
    authored = cpp_source.read_text(encoding="utf-8-sig")
    controller = read(controller_index)
    source_matrix, clip_table = read(mounted_matrix), read(native_clips)
    assert source_matrix["bodySourceControllerIndexSHA256"] == digest(controller_index)
    verified_source(source, controller["source"], controller["sourceSHA256"])
    native_graph = read(room / HEROINE_GRAPH)
    event_graph = None
    if (room / SOURCE_EVENT_GRAPH).is_file():
        event_graph = read(room / SOURCE_EVENT_GRAPH)
        timeline = {key: value for key, value in event_graph.items() if key != "eventTracks"}
        if timeline != native_graph:
            raise ValueError("The source event carrier and companion actor graphs must share body motion")
    chapter_rows = read(chapters)["chapters"]
    references = index_authored_story_motions(read_animation_names(authored), chapter_rows, controller,
                                               source_matrix, native_graph)
    assert len(references) == 57 and sum(len(row["references"]) for row in references.values()) == 363
    for index, row in references.items():
        assert row["identifiedStates"], index
        for state in row["identifiedStates"]:
            native = clip_table[str(state["clipIndex"])]
            guid = state["clipReference"]
            assert native["source"] in controller["externalAssets"][guid], index
            assert native.get("guid", guid) == guid and native["clipIndex"] == state["clipIndex"], index
            clip = verified_source(source, native["source"], native["sourceSHA256"])
            meta = clip.with_suffix(clip.suffix + ".meta").resolve(strict=True)
            assert meta.is_relative_to(source) and META_GUID.search(meta.read_text(encoding="utf-8-sig"))[1] == guid
    graph, routes, unresolved = project_motion_branches(native_graph, source_matrix, controller, clip_table,
                                                        references, trigger_methods(authored))
    for number, row in routes.items():
        assert row["entry"] or row["edges"], number
    source_script = (room / "assets/pomodoro.lua").read_text(encoding="utf-8")
    prior_body = (Path(__file__).with_name("joined_room_story_body.lua")).read_text(encoding="utf-8").strip()
    project_body = story_body_module(graph)
    bindings = {number: {field: route[field] for field in ("signal", "entry", "pulse") if route[field]}
                for number, route in routes.items()}
    timer = replace_once(source_script, prior_body,
                         "local joinedStoryMotions = " + lua_value(bindings) + "\n" + project_body)
    update = "    function presentation:update(dt)\n        music:update(dt)"
    timer = replace_once(timer, update, update.replace("        music", "        if body and body.update then body:update() end\n        music"))
    assert len(timer.encode("utf-8")) <= 1024 * 1024
    metadata = metadata_room or room
    with room_copy(room, output) as staged:
        shutil.copyfile(metadata / "window-catalog-assembly.json", staged / "window-catalog-assembly.json")
        write(staged / HEROINE_GRAPH, graph)
        if event_graph is not None:
            write(staged / SOURCE_EVENT_GRAPH, {**graph, "eventTracks": event_graph["eventTracks"]})
        script = staged / "assets/pomodoro.lua"
        script.write_text(timer, encoding="utf-8", newline="\n")
        refresh_story_module(staged, "reader")
        assert script.stat().st_size <= 1024 * 1024
        update_ui_receipts(staged, scriptSHA256=(digest(room / "assets/pomodoro.lua"), digest(script)))
        document = read(metadata / "joint-room-assembly.json")
        document["scriptSHA256"] = digest(script)
        document["levelSHA256"] = digest(staged / "assets/room.azurelevel")
        document["story"]["encodedBytes"] = script.stat().st_size
        document["story"]["bodySignalInputs"] = len(routes)
        write(staged / "joint-room-assembly.json", document)
        proof = {"controllerSHA256": digest(controller_index), "heroineServiceSHA256": digest(cpp_source),
                 "sourceMatrixSHA256": digest(mounted_matrix), "clipTableSHA256": digest(native_clips),
                 "storySHA256": digest(chapters), "motionGraphSHA256": digest(staged / HEROINE_GRAPH),
                 "inputMotionGraphSHA256": digest(room / HEROINE_GRAPH), "scriptSHA256": digest(script),
                 "sourceReferences": references, "compiledRoutes": routes,
                 "unprojectedTransitions": unresolved}
        if event_graph is not None:
            proof["sourceEventGraphSHA256"] = digest(staged / SOURCE_EVENT_GRAPH)
            proof["unchangedEventTrackCount"] = len(event_graph["eventTracks"])
        write(staged / "formal-story-motion-receipt.json", proof)
    return proof


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for name in ("room", "output"):
        cli.add_argument("--" + name, type=Path, required=True)
    for name in ("source", "chapters", "controller-index", "mounted-matrix", "native-clips"):
        cli.add_argument("--" + name, type=Path)
    cli.add_argument("--metadata-room", type=Path)
    cli.add_argument("--refresh-runtime", action="store_true")
    args = cli.parse_args()
    source_arguments = (args.source, args.chapters, args.controller_index, args.mounted_matrix, args.native_clips)
    if args.refresh_runtime:
        if any(value is not None for value in (*source_arguments, args.metadata_room)):
            cli.error("--refresh-runtime uses the existing formal Room graph and takes --room and --output")
        print(json.dumps(refresh_formal_story_project(args.room, args.output)))
    else:
        if any(value is None for value in source_arguments):
            cli.error("Formal motion assembly requires the source, chapters, controller index, matrix and clips")
        options = vars(args).copy()
        del options["refresh_runtime"]
        project_room(**options)
