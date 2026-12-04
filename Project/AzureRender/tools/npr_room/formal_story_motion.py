"""Mount source-verified story motion branches in a new formal Room project."""

import argparse
import json
from pathlib import Path
import shutil

from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import META_GUID, digest
from tools.npr_room.room_ui_project import replace_once, room_copy, update_ui_receipts
from tools.npr_room.story_chapters import lua_value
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
    project_body = (Path(__file__).with_name("formal_story_motion.lua")).read_text(encoding="utf-8").strip()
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
        update_ui_receipts(staged, scriptSHA256=(digest(room / "assets/pomodoro.lua"), digest(script)))
        document = read(metadata / "joint-room-assembly.json")
        document["scriptSHA256"] = digest(script)
        document["levelSHA256"] = digest(staged / "assets/room.azurelevel")
        document["story"]["encodedBytes"] = len(timer.encode("utf-8"))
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
    for name in ("room", "output", "source", "chapters", "controller-index", "mounted-matrix", "native-clips"):
        cli.add_argument("--" + name, type=Path, required=True)
    cli.add_argument("--metadata-room", type=Path)
    project_room(**vars(cli.parse_args()))
