"""Assemble the original rest monologues, clock gates, profile setting and voice cues."""
import argparse
import gzip
from hashlib import sha256
import json
from pathlib import Path
import re
import shutil
import tempfile

from tools.npr_room.birthday_story_room import EXAMPLES
from tools.npr_room.build_story_signal_room import compile_signals, load
from tools.npr_room.build_voice_room import click_responses, phase_config
from tools.npr_room.catalog_storage import publish_directory
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_achievement_events import section
from tools.npr_room.room_geometry import copy_room_asset, stage_live_audio_media
from tools.npr_room.room_language import FIELDS
from tools.npr_room.smalltalk_room import append_poses, prepare_pose_batch
from tools.npr_room.story_chapters import lua_value
from tools.npr_room.timer_voice import clip_voice_events, timer_voice_motions
from tools.npr_room.timer_voice_motion import resolve_motions

TYPES = {"common": "21", "morning": "2000", "noon": "2001", "evening": "2002",
         "night": "2003", "clock": "2050", "worked": "2100"}
ADDITIONAL = (62, 68, 73)
HANDS = ("Motion3_Start_PressHands", "Base001_Motion3_PressHands", "Motion3_End_PressHands")


def sources(source, inventory, audio_catalog, audio_probe, graph):
    story = load(inventory)
    catalog, native = load(audio_catalog)["slots"], load(audio_probe)["files"]
    banks, media = {}, {}
    for key, category in TYPES.items():
        rows, files = click_responses(story, catalog, native, category, timed=True)
        banks[key] = rows
        media.update((item["guid"], item) for item in files)
    if [len(rows) for rows in banks.values()] != [22, 7, 9, 7, 7, 5, 4]:
        raise ValueError("Unexpected original self talk selection")
    controller = load(graph)
    if digest(source / controller["source"]) != controller["sourceSHA256"]:
        raise ValueError("Unexpected source controller")
    cues = [row for rows in banks.values() for row in rows if "animationCue" in row and row["bodyMotion"] != 3]
    motions = timer_voice_motions(source, controller, {"self": cues})
    return banks, list(media.values()), motions


def prepare(source, inventory, audio_catalog, audio_probe, graph, rig, layout, output):
    _, _, motions = sources(source, inventory, audio_catalog, audio_probe, graph)
    clips = [motions[str(number)]["clips"][0]["clip"] for number in ADDITIONAL]
    prepare_pose_batch(source, clips, rig, layout, output, "selftalk")


def hands_route(assets, room, controller, source):
    graph_path = assets / "heroine/humanoid-motion.json"
    body = load(graph_path)
    durations = load(room / "opening-body-receipt.json")["motions"]

    def binding(name):
        states = [(k, v) for k, v in controller["states"].items() if v["m_Name"] == name]
        clip, = {controller["externalAssets"][v["m_Motion"]["guid"]][0] for _, v in states}
        duration = durations[Path(clip).stem]
        if duration["sourceSHA256"] != digest(source / clip):
            raise ValueError(f"Changed original hand motion: {name}")
        return {"state": name, "clip": clip, "variants": [{"id": k} for k, _ in states]}

    hands = [binding(name) for name in HANDS]
    catalog = {"motions": {"0": {"states": [binding("Base001")]}, "3": {"states": hands}}}
    body, route, bindings = compile_signals(body, controller, catalog, durations, route_name="self-talk-hands",
                                            motion_numbers=("0", "3"))
    selected = {item["name"] for item in bindings.values()}
    loop = {s["clip"]: s.get("loop", True) for s in body["states"] if s["name"].startswith("story-")}
    for state in body["states"]:
        if state["name"] in selected:
            state["loop"] = loop[state["clip"]]
    write(graph_path, body)
    start, middle, end = [next(v for k, v in bindings.items() if k.endswith("." + name)) for name in HANDS]
    edge, = [e for e in body["branches"] if e["from"] == start["name"] and e["to"] == middle["name"]]
    exit_edge, = [e for e in body["branches"] if e["from"] == end["name"]]
    marker, = clip_voice_events(source / hands[0]["clip"])["voiceEvents"]
    if marker["cue"] != 1:
        raise ValueError("Expected the first voice trigger on entry to the hand pose")
    return dict(state=start["name"], seconds=edge["afterSeconds"] + middle["seconds"],
                holdSignal=route["signals"]["3"], releaseSignal=route["signals"]["0"],
                releaseSeconds=exit_edge["afterSeconds"] + exit_edge["blendSeconds"], cues={"1": marker["seconds"]})


def timing(source):
    scene = source / "Assets/App/Scenes/RoomScene.unity"
    raw = scene.read_text(encoding="utf-8-sig")
    fields = {"min": "_talkLotteryDelaySecondsMin", "max": "_talkLotteryDelaySecondsMax",
              "probability": "_selfTalkProbability", "limit": "_oneBreakSelfTalkMax", "reset": "_resetDelaySeconds"}
    result = {}
    for key, name in fields.items():
        value, = re.findall(r"(?m)^  " + name + r": (\d+)\s*$", raw)
        result[key] = int(value)
    return result


def write_script(assets, config, banks, all_motions):
    text = (assets / "pomodoro.lua").read_text(encoding="utf-8")
    declarations = []
    for n in (*ADDITIONAL, 3):
        item = all_motions[str(n)]
        fields = {k: v for k, v in item.items() if k in {"state", "seconds", "holdSignal", "releaseSignal", "releaseSeconds"}}
        markers = ",".join(f"[{k}]={v}" for k, v in item["cues"].items())
        declarations.append(f"timer_voice_program.motions[{n}] = {lua_value(fields)}")
        declarations.append(f"timer_voice_program.motions[{n}].cues = {{{markers}}}")
    for rows in banks.values():
        for row in rows:
            if "animationCue" in row and str(row["animationCue"]) not in all_motions[str(row["bodyMotion"])]["cues"]:
                raise ValueError(f"Missing original cue for {row['group']}")
    text, count = re.subn(r"^function new_timer_voice_action\([^\n]*\).*?^end$", lambda _: "\n".join(
        [*declarations, (EXAMPLES / "timer-voice-action.lua").read_text(encoding="utf-8").strip()]), text, flags=re.M | re.S)
    if count != 1:
        raise ValueError("Expected timer action controller")
    text = section(text, "function new_room_voice(", "function new_work_choice(", (EXAMPLES / "room-voice.lua").read_text(encoding="utf-8"))
    anchor = "function room_timestamp_seconds(" if "function room_timestamp_seconds(" in text else "function new_break_smalltalk_selector("
    text = section(text, anchor, "local smalltalk_config =", (EXAMPLES / "smalltalk.lua").read_text(encoding="utf-8"))
    timer = 'local slot = "pomodoro-settings"'
    if text.count(timer) != 1 or "local self_talk_config =" in text:
        raise ValueError("Expected the ordinary room before self talk installation")
    base, current = text.split(timer)
    canonical = (EXAMPLES / "pomodoro.lua").read_text(encoding="utf-8")
    if current.strip() != canonical.partition(timer)[2].strip():
        if sha256((timer + current).encode()).hexdigest() != "0f601726b311f5621a2b04b077989f8649db3b62f8233e7bfbc21ed6127610a4":
            raise ValueError("Expected the verified idle-face timer")
    program = "\n".join((base, (EXAMPLES / "selftalk.lua").read_text(encoding="utf-8"),
                        phase_config("self_talk_banks",banks, FIELDS), "local self_talk_config = " + lua_value(config),
                        "self_talk_config.banks = self_talk_banks", canonical))
    (assets / "pomodoro.lua").write_text(program, encoding="utf-8", newline="\n")


def write_controls(assets):
    ui = assets / "timer.rml"
    before = '<button id="birthday-open"'
    text = ui.read_text(encoding="utf-8")
    if text.count(before) != 1:
        raise ValueError("Expected the room profile controls")
    text = text.replace("#birthday-panel button, #birthday-open {", "#birthday-panel button, #self-talk-filter, #birthday-open {")
    text = text.replace("#birthday-open:hover {", "#self-talk-filter:hover, #birthday-open:hover {")
    ui.write_text(text.replace(before,'<button id="self-talk-filter" data-action="self-talk-filter"></button>'
                               '<span id="self-talk-status"></span>\n'+before), encoding="utf-8", newline="\n")


def stage(source, inventory, audio_catalog, audio_probe, graph, rig, probe, room, output):
    if output.exists() or output.resolve().is_relative_to(room.resolve()):
        raise ValueError("Expected an independent fresh room")
    banks, media, motions = sources(source, inventory, audio_catalog, audio_probe, graph)
    old = load(room / "timer-motion-receipt.json")
    if old["rigSHA256"] != digest(rig) or load(room / "idle-face-receipt.json")["storySHA256"] != digest(inventory):
        raise ValueError("Unexpected room rig or story inventory")
    skeleton = load(rig)
    clips = [motions[str(n)]["clips"][0] for n in ADDITIONAL]
    rig_path = probe / "timer-voice-rig-selftalk.json"
    if (load(rig_path) != dict(skeleton, clips=[Path(c["clip"]).name for c in clips])
            or digest(probe / "Assets" / skeleton["avatar"]) != digest(source / "Assets/Avatar" / skeleton["avatar"])
            or any(digest(probe / "Assets" / Path(c["clip"]).name) != c["sha256"] for c in clips)):
        raise ValueError("Unexpected native sampling inputs")
    sample = probe / "timer-voice-samples-selftalk.json.gz"
    batch = json.loads(gzip.decompress(sample.read_bytes()))
    if batch["version"] != old["unityVersion"]:
        raise ValueError("Unexpected native sampler build")
    baked = resolve_motions(motions, batch["clips"], ADDITIONAL)
    for number, item in baked.items():
        item["state"] = "story-self-talk-" + number
    with tempfile.TemporaryDirectory(dir=output.parent) as temp:
        root = Path(temp)
        project, assets = root / "room", root / "room/assets"
        shutil.copytree(room / "assets", assets, copy_function=copy_room_asset, ignore=shutil.ignore_patterns(".azure"))
        for item in (room / "project.azureproject", *room.glob("*-receipt.json")):
            shutil.copyfile(item, project / item.name)
        path_for = {item["name"]: item for item in baked.values()}
        names = [(path_for[c["name"]]["state"].removeprefix("story-"), False) for c in batch["clips"]]
        first, parts = append_poses(assets, skeleton, batch["clips"], names, root)
        for i, clip in enumerate(batch["clips"]):
            path_for[clip["name"]]["clipIndex"] = first + i
        all_motions = {**old["motions"], **baked, "3": hands_route(assets, room, load(graph), source)}
        for item in media:
            path = assets / item["asset"]
            if path.exists() and digest(path) != item["sha256"]:
                raise ValueError(f"Unexpected room audio: {path.name}")
        stage_live_audio_media(source, [m for m in media if not (assets / m["asset"]).exists()], assets)
        labels = {"title": "ui_setting_audio_selftalk_onoff", "on": "ui_global_on",
                  "off": "ui_global_off", "error": "ui_common_error_body"}
        locale = {r["ID"]: r for r in load(inventory)["localization"]}
        config = dict(timing=timing(source), labels={k: [locale[v][f] for f in FIELDS] for k, v in labels.items()})
        write_script(assets, config, banks, all_motions)
        write_controls(assets)
        descriptor = load(project / "project.azureproject")
        descriptor["runtime"]["input"]["self-talk-filter"] = []
        write(project / "project.azureproject", descriptor)
        receipt = dict(
            storySHA256=digest(inventory), graphSHA256=digest(graph), timing=config["timing"],
            groups=banks, motions=baked, hands=all_motions["3"], parts=parts, rigSHA256=digest(rig_path),
            sampleBatches=[dict(file=sample.name, sha256=digest(sample))],
            sourceMotionSHA256={k: [c["sha256"] for c in v["clips"]] for k, v in motions.items()},
        )
        write(project / "self-talk-receipt.json", receipt)
        publish_directory(project, output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    choices = parser.add_subparsers(dest="action", required=True)
    for command, extra in (("prepare", ("layout",)), ("stage", ("probe", "room"))):
        sub = choices.add_parser(command)
        for field in ("source", "inventory", "audio-catalog", "audio-probe", "graph", "rig", "output", *extra):
            sub.add_argument("--" + field, type=Path, required=True)
    args = vars(parser.parse_args())
    action = prepare if args.pop("action") == "prepare" else stage
    action(**args)
