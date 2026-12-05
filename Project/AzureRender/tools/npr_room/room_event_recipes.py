"""Resolve authored Room callbacks to chair states and ambient audio records."""

from collections import defaultdict
from pathlib import Path
import re

from tools.npr_room.reference_inventory import META_GUID, digest
from tools.npr_room.skinned_mesh_export import UnityScene

SCRIPT = Path("Assets/Scripts/Assembly-CSharp")
CLIPS = Path("Assets/AnimationClip")
MASTER = Path("Assets/App/BulbulAssets/MasterData/ScriptableObjects")
CHAIR = Path("Assets/AnimatorController/ChairAnimationCtr.controller")
LABEL = re.compile(r"(?m)^\s*(\w+)\s*=\s*(-?\d+)\s*[,}]?")
DIRECT_CHAIR = re.compile(r"ChangeChairAnimation\(ChairAnimationType\.(\w+)\);")
AMBIENT = re.compile(r"\bAmbientSeType\.(\w+)")


def read_text(path):
    return path.read_text(encoding="utf-8-sig")


def method_body(text, method):
    expression = r"\bpublic\s+void\s+" + re.escape(method) + r"\s*\([^)]*\)\s*\{"
    matches = list(re.finditer(expression, text))
    if len(matches) != 1:
        return None
    start = matches[0].end()
    depth = 1
    for index in range(start, len(text)):
        character = text[index]
        depth += (character == "{") - (character == "}")
        if depth == 0:
            return text[start:index]
    raise ValueError(f"Unbalanced source callback: {method}")


def chair_states(controller):
    states, transitions, machines = {}, {}, {}
    for identity, (kind, *_) in controller.documents.items():
        if kind == 1102:
            states[identity] = controller.read(identity)
        elif kind == 1101:
            transitions[identity] = controller.read(identity)
        elif kind == 1107:
            machines[identity] = controller.read(identity)
    by_name = {record["m_Name"]: identity for identity, record in states.items()}
    if len(by_name) != len(states):
        raise ValueError("Chair states must have unique native labels")
    state_routes = {}
    for identity, state in states.items():
        for link in state["m_Transitions"]:
            state_routes[link["fileID"]] = identity
    any_routes = {link["fileID"] for machine in machines.values()
                  for link in machine["m_AnyStateTransitions"]}
    return states, by_name, transitions, state_routes, any_routes


def chair_targets(controller, script, methods):
    states, names, transitions, state_routes, any_routes = chair_states(controller)
    targets, additional = {}, {}
    for method in methods:
        body = method_body(script, method)
        call = DIRECT_CHAIR.fullmatch(body.strip()) if body else None
        if call is None:
            raise ValueError(f"Unsupported chair callback body: {method}")
        target = call[1]
        if target in names:
            targets[method] = {"state": target, "selection": "direct"}
            continue
        matches = [
            (identity, edge) for identity,edge in transitions.items()
            if len(edge["m_Conditions"])==1 and edge["m_Conditions"][0]["m_ConditionEvent"]==target
            and edge["m_Conditions"][0]["m_ConditionMode"]==1
        ]
        (identity, edge), = matches
        if (edge["m_HasExitTime"] or edge["m_TransitionDuration"] or edge["m_TransitionOffset"]
                or identity not in state_routes and identity not in any_routes):
            raise ValueError(f"Unsupported chair trigger: {target}")
        target = states[edge["m_DstState"]["fileID"]]["m_Name"]
        recipe = {"state": target, "selection": "trigger", "transition": identity}
        if identity in state_routes:
            origin = states[state_routes[identity]]["m_Name"]
            recipe["from"] = origin
            additional[origin] = True
        targets[method] = recipe

    selected = {value["state"] for value in targets.values()} | additional.keys()
    timeline = {}
    for label in selected:
        state = states[names[label]]
        edges = [transitions[t["fileID"]] for t in state["m_Transitions"]]
        unconditional = [edge for edge in edges if not edge["m_Conditions"] and edge["m_HasExitTime"]
                         and edge["m_DstState"]["fileID"] in states]
        if len(unconditional) > 1:
            raise ValueError(f"Unsupported competing chair exits: {label}")
        if unconditional:
            edge = unconditional[0]
            target = states[edge["m_DstState"]["fileID"]]["m_Name"]
            if target in selected and not edge["m_TransitionDuration"] and not edge["m_TransitionOffset"]:
                timeline[label] = {"to": target, "exitFraction": edge["m_ExitTime"]}
    return targets, {label: states[names[label]] for label in sorted(selected)}, timeline


def compile_chair(root, methods):
    source, script_path = root / CHAIR, root / SCRIPT / "HeroineUseObjectController.cs"
    targets, states, timeline = chair_targets(UnityScene(source), read_text(script_path), methods)
    remaining={state["m_Motion"]["guid"] for state in states.values()}
    media={}
    for sidecar in (root/CLIPS).glob("*.anim.meta"):
        identity=META_GUID.search(read_text(sidecar))
        if identity and identity[1] in remaining:
            if identity[1] in media:
                raise ValueError(f"Ambiguous chair motion: {identity[1]}")
            media[identity[1]]=sidecar.with_suffix("")
    if media.keys()!=remaining:
        raise ValueError(f"Missing chair clips: {remaining-media.keys()}")
    records={}
    for name,state in states.items():
        motion=state["m_Motion"]
        if motion["fileID"]!=7400000 or state["m_Speed"]!=1 or state.get("m_SpeedParameterActive"):
            raise ValueError(f"Unsupported chair clock: {name}")
        clip=media[motion["guid"]]
        records[name]={"guid":motion["guid"],"source":clip.relative_to(root).as_posix(),"sha256":digest(clip)}
    return {"callbacks":targets,"states":records,"timeline":timeline,
            "controllerSHA256":digest(source),"scriptSHA256":digest(script_path)}


def sound_definition(body):
    if body is None:
        return None
    types = set(AMBIENT.findall(body))
    if len(types)!=1 or re.search(r"\b(if|switch)\s*\(",body):
        return None
    signal,=types
    direct_stop = r"\s*_ambientSeService\.Stop\(AmbientSeType\."+signal+r"\);\s*"
    local_stop = (r"\s*AmbientSeType\s+(\w+)\s*=\s*AmbientSeType\."+signal
                  +r";\s*_ambientSeService\.Stop\(\1\);\s*")
    if re.fullmatch(direct_stop,body) or re.fullmatch(local_stop,body):
        return signal,"stop"
    if (re.search(r"_ambientSeService\.Play\(new AmbientSeParam",body)
            and re.search(r"\bIsAllowsDuplicate\s*=\s*false\b",body)
            and "GetVolume(" in body and "Pitch =" not in body):
        return signal,"start"
    return None


def ambient_sources(root):
    enum_path = root/SCRIPT/"Bulbul/AmbientSeType.cs"
    volume_source = root/SCRIPT/"Bulbul/AmbientSeVolumeMaster.cs"
    media_path, volume_path = (root/MASTER/name for name in ("AmbientSeMaster.asset", "AmbientSeVolumeMaster.asset"))
    master = UnityScene(media_path).read(11400000)
    media = {row["AmbientSeSound"]:row["AudioClip"]["guid"] for row in master["AmbientSeSounds"]}
    gains = UnityScene(volume_path).read(11400000)
    volume_fields = dict(re.findall(r"case AmbientSeType\.(\w+):\s*return (\w+);",read_text(volume_source)))
    enum = {name:int(index) for name,index in LABEL.findall(read_text(enum_path))}

    def resolve(sound):
        guid = media[enum[sound]]
        field = volume_fields.get(sound)
        gain = float(gains[field]) if field is not None else 1.0
        if not 0 <= gain <= 1:
            raise ValueError(f"Unexpected source audio gain: {sound}")
        return guid, gain

    return (enum_path, volume_source, media_path, volume_path), resolve


def compile_audio(root, methods, catalog):
    script_path = root/SCRIPT/"MotionSoundController.cs"
    sources, resolve = ambient_sources(root)
    script = read_text(script_path)
    recipes, unmatched = {}, []
    for name in methods:
        recipe = sound_definition(method_body(script,name))
        if recipe is None:
            unmatched.append(name)
            continue
        sound, action = recipe
        guid, gain = resolve(sound)
        recipes[name] = {"action":action, "sound":sound, "guid":guid, "gain":gain, **catalog["slots"][guid]}
    return {"callbacks":recipes,"unmatched":unmatched,"sources":{
        path.relative_to(root).as_posix():digest(path) for path in (script_path, *sources)}}
