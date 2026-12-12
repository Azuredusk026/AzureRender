"""Install Room keyboard actions on a staged project with the native body and prop graphs."""

import argparse
import json
from pathlib import Path
import re
import tempfile

from tools.npr_room.story_chapters import lua_value


CONFIG = json.loads(Path(__file__).with_name("room-seated-actions.json").read_bytes())
if CONFIG["schemaVersion"] != 1:
    raise ValueError("Unsupported Room seated action configuration")
BEGIN = "-- Begin Room seated actions"
END = "-- End Room seated actions"
EYE_PARENT = ("Character/Character/Character/Character_Hips/Character_Spine/"
              "Character_Spine1/Character_Spine2/Character_Neck/Character_Head/")


def read(path):
    return json.loads(path.read_bytes())


def compile_routes(assets, inputs):
    body = read(assets / "heroine/body-with-novel.gltf")
    indices = {clip["name"]: i for i, clip in enumerate(body["animations"])}
    graphs = {}
    starts = {}
    chair_states = {state["name"] for state in read(assets / "chair-motion.json")["states"]}
    chair_events = CONFIG["chairStarts"]
    for part in ("body-with-novel", "face", "hair", "top", "bottom", "jacket", "socks", "cup", "pen"):
        graph = read(assets / f"heroine/native-layers-{part}.json")
        if part == "body-with-novel":
            for track in graph["eventTracks"]:
                for event in track["events"]:
                    if event["seconds"] == 0 and event["name"] in chair_events:
                        state = chair_events[event["name"]]
                        if state not in chair_states:
                            raise ValueError(f"Missing chair state {state}")
                        starts[track["clip"]] = {"chair": state, "event": event["name"]}
        graphs[part] = {row["name"]: row.get("clip") for row in graph["states"]}

    def cue(name):
        clip = indices[name]
        states = [state for state, index in graphs["body-with-novel"].items() if index == clip]
        if not states or any(mapping.get(states[0]) != clip for mapping in graphs.values()):
            raise ValueError(f"Inconsistent Room motion binding for {name}")
        samplers = body["animations"][clip]["samplers"]
        duration = max(body["accessors"][s["input"]]["max"][0] for s in samplers)
        if not 0 < duration < 120:
            raise ValueError(f"Invalid action duration for {name}")
        return {"state": states[0], "seconds": duration, **starts.get(clip, {})}

    routes = []
    for row in CONFIG["actions"]:
        name, key, clips = row["name"], row["key"], row["clips"]
        action = f"room-seated-{name}"
        if any(key in keys and label != action for label, keys in inputs.items()):
            raise ValueError(f"Room action key {key} already in use")
        if inputs.get(action, [key]) != [key]:
            raise ValueError(f"Existing binding differs for {action}")
        inputs[action] = [key]
        route = {"input": action, "steps": [cue(clip) for clip in clips]}
        if "close" in row:
            route["close"] = [cue(row["close"])]
        if "gazeSeconds" in row:
            route.update(gaze=True, steps=[{"seconds": row["gazeSeconds"]}])
        routes.append(route)
    return routes


def insert_once(source, anchor, code):
    if source.count(anchor) != 1:
        raise ValueError(f"Expected one Room script anchor for {anchor!r}")
    return source.replace(anchor, f"{BEGIN}\n{code}\n{END}\n{anchor}")


def bind_script(source, routes):
    source = re.sub(rf"(?ms)^{BEGIN}\n.*?^{END}\n", "", source)
    identity = re.search(r'expression-v1-fnv64:[0-9a-f]{16}', next(
        (line for line in source.splitlines() if line.startswith("local story_face_tracks = ")), ""))
    if not identity:
        raise ValueError("Room face tracks require a skeleton fingerprint")
    gaze = {"schemaVersion": 4, "id": "room-gaze", "skeletonFingerprint": identity.group(),
            "gaze": {"targetModel": "TARGET", "eyes": [
                {"path": EYE_PARENT + "Character_" + eye, "localForward": [-1, 0, 0],
                 "maxAngleDegrees": "ANGLE"} for eye in ("LeftEye", "RightEye")]}}
    template = json.dumps(gaze, separators=(",", ":")).replace('"TARGET"', 'TARGET').replace('"ANGLE"', 'ANGLE')
    controller = Path(__file__).with_name("room-seated-actions.lua").read_text(encoding="utf-8")
    program = insert_once(source, "local function announceTimer",
                          f"local room_seated_gaze = {lua_value(template)}\n{controller}\nlocal seatedAction, seatedBusy")
    program = insert_once(program, "    settings = loadSettings()",
                          f"    seatedAction = new_room_seated_actions(self, {lua_value(routes)}, setHeroineState)")
    program = insert_once(program, "    if roomOpening and not birthdaySpeaking",
                          '    if seatedBusy then\n'
                          '        seatedBusy = seatedAction(dt)\n'
                          '        if seatedBusy then return end\n'
                          '    end')
    program = insert_once(program, "    if roomToolbar then roomToolbar:update(not not",
                          '    if phase == "idle" and not (speaking or choiceSpeaking or birthdaySpeaking\n'
                          '        or smallSpeaking or timerVoiceActive) and seatedAction(dt) then\n'
                          '        seatedBusy = true\n'
                          '        return\n'
                          '    end')
    program = insert_once(program, "            applied = applied or batch.dispatch(event)",
                          '            if seatedChairEvent == name then\n'
                          '                seatedChairEvent, applied = nil, "chair"\n'
                          '            end')
    if len(program.encode("utf-8")) > 1024**2:
        raise ValueError("Room timer exceeds the script size limit")
    return program


def install(room):
    project = room / "project.azureproject"
    script = room / "assets/pomodoro.lua"
    contract = read(project)
    routes = compile_routes(room / "assets", contract["runtime"]["input"])
    original = script.read_bytes()
    program = bind_script(original.decode("utf-8"), routes)
    # Replace directory entries to preserve the source of any staging hardlinks.
    with tempfile.TemporaryDirectory(dir=room, prefix=".seated-") as tmp:
        staged = Path(tmp)
        pending = staged / script.name
        pending.write_bytes(program.encode("utf-8"))
        descriptor = staged / project.name
        descriptor.write_bytes((json.dumps(contract, ensure_ascii=False, indent=2) + "\n").encode("utf-8"))
        pending.replace(script)
        try:
            descriptor.replace(project)
        except OSError:
            pending.write_bytes(original)
            pending.replace(script)
            raise


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("room", type=Path, help="Staged Room directory with project.azureproject")
    install(parser.parse_args().room)
