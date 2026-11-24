"""Stage the first ordinary room small talk with its sampled looping tea pose."""
import argparse
import gzip
from hashlib import sha256
import json
import os
import re
from pathlib import Path
import shutil
import tempfile

from tools.build_face_sdf import parse_glb
from tools.npr_room.birthday_story_room import EXAMPLES, compile_spoken_chapter
from tools.npr_room.build_work_calendar import PARAMETER_ASSET
from tools.npr_room.catalog_storage import publish_directory
from tools.npr_room.humanoid_clip_export import export_model
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_achievement_events import restore_on_update
from tools.npr_room.room_geometry import HEROINE_PARTS, copy_room_asset, stage_live_audio_media
from tools.npr_room.skinned_mesh_export import UnityScene
from tools.npr_room.story_body_sources import OPENING_ROUTES
from tools.npr_room.story_chapters import lua_value

GROUP = "smalltalk_01"
TEA = "BreakBase004"


def original_pose(source, graph_path):
    graph = json.loads(graph_path.read_bytes())
    if digest(source / graph["source"]) != graph["sourceSHA256"]:
        raise ValueError("Expected the original animation graph")
    state, = (value for value in graph["states"].values() if value["m_Name"] == TEA)
    clip, = graph["externalAssets"][state["m_Motion"]["guid"]]
    if (state["m_Speed"] != 1 or state["m_SpeedParameterActive"] or state["m_Motion"]["fileID"] != 7400000
            or not (source / clip).resolve(strict=True).is_relative_to((source / "Assets/AnimationClip").resolve())
            or "m_LoopTime: 1" not in (source / clip).read_text(encoding="utf-8-sig")):
        raise ValueError("Expected the looping original tea pose")
    return clip, state["m_Motion"]["guid"]


def prepare_pose_batch(source, clips, rig, layout, output, batch):
    skeleton = json.loads(rig.read_bytes())
    avatar = skeleton["avatar"]
    if Path(avatar).name != avatar:
        raise ValueError("Expected a named source Avatar")
    files = {f"Assets/{Path(clip).name}": source / clip for clip in clips}
    files[f"Assets/{avatar}"] = source / "Assets/Avatar" / avatar
    assets = {**files, **{key + ".meta": Path(str(path) + ".meta") for key, path in files.items()},
              "Assets/Editor/TimerHumanoidSampler.cs": Path(__file__).with_name("unity") / "TimerHumanoidSampler.cs",
              "Packages/manifest.json": layout / "Packages/manifest.json",
              "ProjectSettings/ProjectVersion.txt": layout / "ProjectSettings/ProjectVersion.txt"}
    output.mkdir()
    for name, path in assets.items():
        target = output / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(path, target)
    write(output / f"timer-voice-rig-{batch}.json", dict(skeleton, clips=[Path(clip).name for clip in clips]))
    return digest(files[f"Assets/{avatar}"])


def prepare(source, graph, rig, layout, output):
    clip, guid = original_pose(source, graph)
    avatar_hash = prepare_pose_batch(source, [clip], rig, layout, output, "smalltalk")
    return dict(graphSHA256=digest(graph), sourceRigSHA256=digest(rig), clip=clip, guid=guid,
                sourceSHA256=digest(source / clip), avatarSHA256=avatar_hash, loop=True, state=TEA)


def content(source, inventory, catalog, native):
    story = json.loads(inventory.read_bytes())
    chapter, media = compile_spoken_chapter(story, json.loads(catalog.read_bytes())["slots"],
                                          json.loads(native.read_bytes())["files"], GROUP, 23, 6)
    groups = sorted((g for g in story["groups"] if g["Scenario"] == "23"), key=lambda g: int(g["EpisodeNumber"]))
    rules = [dict(group=g["ID"], unlock=g["UnlockStoryEpisode"], timing=g["PlayTiming"], content=g["ContentType"],
                  unseen=float(g["Arg1"]), seen=float(g["Arg2"])) for g in groups]
    if len(rules) != 7 or any(r["content"] not in {"None", "SmallTalk_CatHeadphone"} for r in rules):
        raise ValueError("Unexpected original small talk lottery")
    interval = UnityScene(source / PARAMETER_ASSET).read(11400000)["SmallTalkData"]["intervalMinutes"] * 60
    if interval <= 0:
        raise ValueError("Expected a positive small talk interval")
    states = {str(i): "story-" + (TEA if i == 750 else OPENING_ROUTES[i][0])
              for i in {r["bodyMotion"] for r in chapter["commands"]} if i >= 0}
    return dict(chapter=chapter, states=states, interval=interval, rules=rules), media


def append_poses(assets, rig, clips, states, temporary):
    graph_path = assets / "heroine/humanoid-motion.json"
    graph = json.loads(graph_path.read_bytes())
    names, parts = None, {}
    for part in HEROINE_PARTS:
        path = assets / "heroine" / (part + ".glb")
        document, _ = parse_glb(path)
        animations = [entry["name"] for entry in document["animations"]]
        if names is not None and names != animations:
            raise ValueError("Expected the same ordered body clips on every character part")
        names = animations
        target = temporary / path.name
        channels = export_model(path, target, rig["nodes"], clips)
        os.replace(target, path)
        parts[part] = dict(channels=channels, sha256=digest(path))
    if {state["clip"] for state in graph["states"]} != set(range(len(names))):
        raise ValueError("The animator graph and character clip indices differ")
    for offset, (state, loop) in enumerate(states):
        graph["states"].append(dict(name="story-" + state, clip=len(names) + offset, loop=loop))
    write(graph_path, graph)
    return len(names), parts


def stage(source, inventory, catalog, native, graph, probe, room, output):
    if output.exists() or output.resolve().is_relative_to(room.resolve()):
        raise ValueError("Expected a fresh room destination outside the input")
    origin, guid = original_pose(source, graph)
    pose_inputs = json.loads((probe.parent / "inputs.json").read_bytes())
    if pose_inputs["sourceSHA256"] != digest(source / origin) or pose_inputs["guid"] != guid:
        raise ValueError("Recorded motion source differs from the requested tea pose")
    rig = json.loads((probe / "timer-voice-rig-smalltalk.json").read_bytes())
    if rig["clips"] != [Path(origin).name] or digest(probe / "Assets" / rig["clips"][0]) != pose_inputs["sourceSHA256"]:
        raise ValueError("Native sample inputs differ from the original clip")
    sample = probe / "timer-voice-samples-smalltalk.json.gz"
    with gzip.open(sample, "rt", encoding="utf-8-sig") as stream:
        result = json.load(stream)
    clip, = result["clips"]
    raw = (source / origin).read_text(encoding="utf-8-sig")
    rate = float(re.search(r"(?m)^  m_SampleRate: ([\d.]+)$", raw)[1])
    last_key = max(float(t) for t in re.findall(r"(?m)^ +time: ([\d.]+)$", raw))
    if (clip["name"] != Path(origin).stem or not clip["human"] or clip["rate"] != rate
            or abs(clip["length"] - last_key) > 1e-5 or len(clip["frames"]) != round(last_key * rate) + 1):
        raise ValueError("Native tea pose samples differ from the original curve keys")
    config, media = content(source, inventory, catalog, native)
    if json.loads((room / "birthday-story-receipt.json").read_bytes())["storySHA256"] != digest(inventory):
        raise ValueError("Expected this localized room to use the same original story inventory")
    script = (room / "assets/pomodoro.lua").read_text(encoding="utf-8")
    anchor = 'local slot = "pomodoro-settings"'
    if script.count(anchor) != 1 or "local smalltalk_config =" in script:
        raise ValueError("Expected a localized timer before small talk installation")
    prefix, _, timer = script.partition(anchor)
    timer = anchor + timer
    if "smallTalk = new_room_smalltalk(" not in timer:
        if sha256(timer.encode()).hexdigest() != "c368b0655d42dfe6e26da34ba3000f202cce8ed2c0f871bfbf421fcfa2d97d9c":
            raise ValueError("Expected the verified room timer or its current small talk hooks")
        timer = (EXAMPLES / "pomodoro.lua").read_text(encoding="utf-8")
    start, end = "function room_birthday_today(", "local birthday_story_config ="
    if prefix.count(start) != 1 or prefix.count(end) != 1:
        raise ValueError("Expected the original spoken birthday story driver")
    prefix = prefix[:prefix.index(start)] + (EXAMPLES / "birthday-story.lua").read_text(encoding="utf-8") + "\n" + prefix[prefix.index(end):]
    program = "\n".join((prefix, (EXAMPLES / "smalltalk.lua").read_text(encoding="utf-8"),
                         "local smalltalk_config = " + lua_value(config), timer))
    program = restore_on_update(program)
    with tempfile.TemporaryDirectory(prefix="room-smalltalk-", dir=output.parent) as root:
        temporary = Path(root)
        project = temporary / "project"
        assets = project / "assets"
        shutil.copytree(room / "assets", assets, copy_function=copy_room_asset, ignore=shutil.ignore_patterns(".azure"))
        for path in (room / "project.azureproject", *room.glob("*-receipt.json")):
            shutil.copyfile(path, project / path.name)
        index, parts = append_poses(assets, rig, [clip], [(TEA, True)], temporary)
        for part in parts.values():
            part["channels"] = part["channels"][clip["name"]]
        stage_live_audio_media(source, media, assets)
        (assets / "pomodoro.lua").write_text(program, encoding="utf-8", newline="\n")
        write(project / "smalltalk-receipt.json", dict(group=GROUP, storySHA256=digest(inventory),
              sourcePose=pose_inputs, sampleSHA256=digest(sample), unityVersion=result["version"],
              rigSHA256=digest(probe / "timer-voice-rig-smalltalk.json"),
              sampleBatches=[dict(file=sample.name, sha256=digest(sample))],
              motions={"750": dict(name=clip["name"], clipIndex=index, seconds=clip["length"], loop=True)},
              clipIndex=index, frames=len(clip["frames"]), intervalSeconds=config["interval"], parts=parts,
              clips=[dict(row=row["row"], asset=m["asset"], sha256=m["sha256"])
                     for row, m in zip(config["chapter"]["commands"], media)]))
        publish_directory(project, output)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    sub = cli.add_subparsers(dest="action", required=True)
    for command, args in (("prepare", ("source", "graph", "rig", "layout", "output")),
                          ("stage", ("source", "inventory", "catalog", "native", "graph", "probe", "room", "output"))):
        parser = sub.add_parser(command)
        for name in args:
            parser.add_argument("--" + name, type=Path, required=True)
    values = vars(cli.parse_args())
    if values.pop("action") == "prepare":
        write(values["output"].parent / "inputs.json", prepare(**values))
    else:
        stage(**values)
