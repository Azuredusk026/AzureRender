"""Stage the original fifth idle conversation and its motion graph."""
import argparse
import gzip
import json
from pathlib import Path
import re
import shutil
import tempfile

from tools.npr_room.birthday_story_room import EXAMPLES, compile_spoken_chapter
from tools.npr_room.build_story_signal_room import compile_signals, load
from tools.npr_room.catalog_storage import publish_directory
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_geometry import copy_room_asset, stage_live_audio_media
from tools.npr_room.smalltalk_room import append_poses, content, prepare_pose_batch
from tools.npr_room.story_chapters import lua_value
from tools.npr_room.story_routes import COMMAND_ENUM, command_names

GROUP = "smalltalk_05"
STATES = ("Base001_Motion14_Start_LookPenguin", "Motion14_Loop_Lookpenguin", "Motion14_End_Lookpenguin")


def origins(source, graph):
    controller = load(graph)
    if digest(source / controller["source"]) != controller["sourceSHA256"]:
        raise ValueError("Unexpected original controller")
    result = []
    for name in STATES:
        (key, state), = ((k, v) for k, v in controller["states"].items() if v["m_Name"] == name)
        guid = state["m_Motion"]["guid"]
        path, = controller["externalAssets"][guid]
        if (state["m_Speed"] != 1 or state["m_SpeedParameterActive"] or state["m_Motion"]["fileID"] != 7400000
                or not (source / path).resolve(strict=True).is_relative_to((source / "Assets/AnimationClip").resolve())):
            raise ValueError(f"Unexpected original motion for {name}")
        result.append(dict(name=name, path=path, stateId=key, guid=guid, sha256=digest(source / path)))
    return result


def prepare(source, graph, rig, layout, output):
    clips = origins(source, graph)
    avatar = prepare_pose_batch(source, [c["path"] for c in clips], rig, layout, output, "penguin")
    write(output.parent / "inputs.json", dict(clips=clips, avatarSHA256=avatar, rigSHA256=digest(rig), graphSHA256=digest(graph)))


def animation_route(room, graph_path, controller, clips, records, first):
    graph = load(graph_path)
    durations = load(room / "opening-body-receipt.json")["motions"]
    base = [(key, value) for key, value in controller["states"].items() if value["m_Name"] == "Base001"]
    base_clip, = {controller["externalAssets"][value["m_Motion"]["guid"]][0] for _, value in base}
    base_row = dict(state="Base001", clip=base_clip, variants=[dict(id=k) for k, _ in base])
    look, motions = [], {}
    for offset, (record, clip) in enumerate(zip(records, clips, strict=True)):
        look.append(dict(state=record["name"], clip=record["path"], variants=[dict(id=record["stateId"])]))
        motion = dict(name=clip["name"], clipIndex=first + offset, seconds=clip["length"], frames=len(clip["frames"]))
        motions[record["name"]] = durations[clip["name"]] = motion
    catalog = {"motions": {"0": {"states": [base_row]}, "14": {"states": look}}}
    graph.setdefault("timeline", [])
    graph["schemaVersion"] = max(graph["schemaVersion"], 3)
    loop_by_clip = {state["clip"]: state.get("loop", True) for state in graph["states"] if state["name"].startswith("story-")}
    graph, route, bindings = compile_signals(graph, controller, catalog, durations, route_name="smalltalk-penguin",
                                            motion_numbers=("0", "14"))
    bound = {item["name"] for item in bindings.values()}
    for state in graph["states"]:
        if state["name"] in bound:
            state["loop"] = loop_by_clip[state["clip"]]
    write(graph_path, graph)
    return route, motions, bindings


def program(room, config):
    script = (room / "assets/pomodoro.lua").read_text(encoding="utf-8")
    start, end, small, timer = ("function room_birthday_today(", "local birthday_story_config =",
                                "function new_break_smalltalk_selector(", 'local slot = "pomodoro-settings"')
    if "function room_timestamp_seconds(" in script:
        small = "function room_timestamp_seconds("
    if any(script.count(anchor) != 1 for anchor in (start, end, small, timer, "local smalltalk_config =")):
        raise ValueError("Expected the verified ordinary small talk room")
    return "\n".join((script[:script.index(start)], (EXAMPLES / "birthday-story.lua").read_text(encoding="utf-8"),
                      script[script.index(end):script.index(small)], (EXAMPLES / "smalltalk.lua").read_text(encoding="utf-8"),
                      "local smalltalk_config = " + lua_value(config), script[script.index(timer):]))


def stage(source, inventory, catalog, native, graph, rig, probe, room, output):
    if output.exists() or output.resolve().is_relative_to(room.resolve()):
        raise ValueError("Expected a fresh independent output")
    config, _ = content(source, inventory, catalog, native)
    story = load(inventory)
    codes = {name: str(number) for number, name in command_names((source / COMMAND_ENUM).read_text(encoding="utf-8-sig")).items()}
    chapter, media = compile_spoken_chapter(story, load(catalog)["slots"], load(native)["files"], GROUP, 23, 6,
                                            episode=5, motion_code=codes["ChangeMotion"])
    config["chapters"] = [config.pop("chapter"), chapter]
    records = origins(source, graph)
    inputs = load(probe.parent / "inputs.json")
    rig_path = probe / "timer-voice-rig-penguin.json"
    original_rig = load(rig)
    if digest(rig) != inputs["rigSHA256"]:
        raise ValueError("Unexpected source rig identity")
    rig = load(rig_path)
    if (records != inputs["clips"] or digest(graph) != inputs["graphSHA256"]
            or digest(probe / "Assets" / rig["avatar"]) != inputs["avatarSHA256"]
            or rig != dict(original_rig, clips=[Path(record["path"]).name for record in records])
            or load(room / "smalltalk-receipt.json")["storySHA256"] != digest(inventory)):
        raise ValueError("Unexpected small talk room or pose sampling inputs")
    sample = probe / "timer-voice-samples-penguin.json.gz"
    with gzip.open(sample, "rt", encoding="utf-8-sig") as stream:
        batch = json.load(stream)
    by_name = {clip["name"]: clip for clip in batch["clips"]}
    clips, states = [], []
    for record in records:
        path = source / record["path"]
        clip = by_name[path.stem]
        raw = path.read_text(encoding="utf-8-sig")
        rate = float(re.search(r"(?m)^  m_SampleRate: ([\d.]+)$", raw)[1])
        if (digest(probe / "Assets" / path.name) != record["sha256"] or not clip["human"] or clip["rate"] != rate
                or len(clip["frames"]) != round(clip["length"] * rate) + 1):
            raise ValueError(f"Unexpected pose samples for {path.name}")
        clips.append(clip)
        states.append((record["name"], bool(int(re.search(r"(?m)^    m_LoopTime: ([01])$", raw)[1]))))
    with tempfile.TemporaryDirectory(dir=output.parent) as temporary:
        project = Path(temporary) / "project"
        assets = project / "assets"
        shutil.copytree(room / "assets", assets, copy_function=copy_room_asset, ignore=shutil.ignore_patterns(".azure"))
        for item in (room / "project.azureproject", *room.glob("*-receipt.json")):
            shutil.copyfile(item, project / item.name)
        first, parts = append_poses(assets, rig, clips, states, Path(temporary))
        route, motions, bindings = animation_route(room, assets / "heroine/humanoid-motion.json", load(graph), clips, records, first)
        config["routes"] = {GROUP: route}
        stage_live_audio_media(source, media, assets)
        (assets / "pomodoro.lua").write_text(program(room, config), encoding="utf-8", newline="\n")
        lines = [r for r in chapter["commands"] if r["command"] == "Text"]
        write(project / "smalltalk-penguin-receipt.json", dict(group=GROUP, storySHA256=digest(inventory), sourcePose=inputs,
              rigSHA256=digest(rig_path), sampleSHA256=digest(sample), sampleBatches=[dict(file=sample.name, sha256=digest(sample))],
              parts=parts, motions=motions, bindings=bindings, intervalSeconds=config["interval"], unityVersion=batch["version"],
              rows=story["commandsByGroup"][GROUP], clips=[dict(row=r["row"], asset=m["asset"], sha256=m["sha256"],
              seconds=r["frames"]/r["sampleRate"]) for r, m in zip(lines, media, strict=True)]))
        publish_directory(project, output)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    sub = cli.add_subparsers(dest="action", required=True)
    for action, fields in (("prepare", ("source", "graph", "rig", "layout", "output")),
                           ("stage", ("source", "graph", "rig", "inventory", "catalog", "native", "probe", "room", "output"))):
        parser = sub.add_parser(action)
        for field in fields:
            parser.add_argument("--" + field, type=Path, required=True)
    args = vars(cli.parse_args())
    (prepare if args.pop("action") == "prepare" else stage)(**args)
