"""Stage a source Animator and face bindings for an offline Unity layer trace."""

import argparse
import json
from pathlib import Path
import shutil

from tools.build_face_sdf import parse_glb
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest


def layer_state_records(controller, name):
    layer, = [layer for layer in controller["layers"] if layer["m_Name"] == name]
    machine = controller["machines"][str(layer["m_StateMachine"]["fileID"])]
    records = {str(item["m_State"]["fileID"]): controller["states"][str(item["m_State"]["fileID"])]
               for item in machine["m_ChildStates"]}
    if len(records) != len(machine["m_ChildStates"]):
        raise ValueError(f"Duplicate serialized state identity in {name}")
    return machine, records


def motion_source(controller, state):
    pointer = state["m_Motion"]
    guid = pointer.get("guid")
    paths = controller["externalAssets"].get(guid, ())
    if not pointer.get("fileID") or len(paths) != 1 or Path(paths[0]).suffix != ".anim":
        raise ValueError(f"State requires one serialized animation clip: {state['m_Name']}")
    return guid, paths[0]


def collect_facial_routes(controller, machine, records, numbers):
    routes = {}
    selected = set()
    for pointer in machine["m_AnyStateTransitions"]:
        transition = controller["stateTransitions"][str(pointer["fileID"])]
        condition, = transition["m_Conditions"]
        number = condition["m_EventTreshold"]
        if (condition["m_ConditionEvent"] != "Facial" or condition["m_ConditionMode"] != 6
                or type(number) is not int or number < 0 or not transition["m_HasFixedDuration"]
                or transition["m_HasExitTime"]):
            raise ValueError("Expected a fixed-duration transition for the Facial integer")
        if numbers is not None and number not in numbers:
            continue
        identity = str(transition["m_DstState"]["fileID"])
        state = records[identity]
        if number in routes or identity in selected:
            raise ValueError(f"Ambiguous facial parameter or state identity: {number}")
        guid, source = motion_source(controller, state)
        metadata = {"stateFileID": identity, "motionGuid": guid, "source": source}
        if numbers is not None:
            metadata = {}
        routes[number] = {"name": state["m_Name"], "blend": transition["m_TransitionDuration"], **metadata}
        selected.add(identity)
    if numbers is None and selected != set(records):
        raise ValueError("Some facial states have no source parameter route")
    if numbers is not None and set(routes) != numbers:
        raise ValueError("Opening expressions do not resolve to the source graph")
    return routes, selected


def collect_sources(source, controller, numbers, layer_names):
    source = source.resolve(strict=True)
    wanted = {controller["source"]: controller["sourceSHA256"]}
    routes = {}
    for name in layer_names:
        machine, records = layer_state_records(controller, name)
        if name == "Facial":
            routes, selected = collect_facial_routes(controller, machine, records, numbers)
            records = {identity: record for identity, record in records.items() if identity in selected}
        for state in records.values():
            _, relative = motion_source(controller, state)
            path = (source / relative).resolve(strict=True)
            if not path.is_relative_to(source / "Assets/AnimationClip"):
                raise ValueError(f"Animation clip is outside the source animation directory: {relative}")
            wanted[relative] = digest(path)
    return wanted, routes


def stage(source, project, graph, chapter_file, model, body_morphs=None, additive_overlays=False):
    controller = json.loads(graph.read_bytes())
    chapters = json.loads(chapter_file.read_bytes())["chapters"]
    numbers = {row["faceMotion"] for chapter in chapters for row in chapter["commands"]
               if "faceMotion" in row and row["faceMotion"] >= 0} | {18}
    layers = ("Facial", "Talk", "LookPlayer", "plankshake") if additive_overlays else ("Facial", "Talk", "LookPlayer")
    wanted, routes = collect_sources(source, controller, numbers, layers)

    bodies = {}
    if body_morphs:
        bodies = json.loads(body_morphs.read_bytes())["clips"]
        if any(row["relative"] in wanted for row in bodies.values()):
            raise ValueError("Body probe inputs overlap the facial layer")
        wanted.update({row["relative"]: row["sha256"] for row in bodies.values()})

    sampler = Path(__file__).with_name("unity") / "StoryFaceControllerProbe.cs"
    assets = project / "Assets"
    for relative, sha in wanted.items():
        original = (source / relative).resolve(strict=True)
        if not original.is_relative_to(source / "Assets") or digest(original) != sha:
            raise ValueError(f"Changed source animation: {original}")
        for suffix in ("", ".meta"):
            path = Path(str(original) + suffix)
            target = project / (relative + suffix)
            target.parent.mkdir(parents=True, exist_ok=True)
            if target.exists():
                if digest(target) != digest(path):
                    raise ValueError(f"Staged animation differs: {target}")
            else:
                shutil.copyfile(path, target)
    shutil.copyfile(sampler, assets / "Editor/StoryFaceControllerProbe.cs")
    plank_sampler = sampler.with_name("StoryPlankControllerProbe.cs")
    if additive_overlays:
        shutil.copyfile(plank_sampler, assets / "Editor/StoryPlankControllerProbe.cs")

    gltf, _ = parse_glb(model)
    mesh, = gltf["meshes"]
    names, weights = mesh["extras"]["targetNames"], mesh["weights"]
    if len(names) != 57 or len(set(names)) != 57 or len(weights) != len(names):
        raise ValueError("Expected all source face bindings")
    config = {"names": names, "defaults": [weight * 100 for weight in weights],
              "bodyClips": [row["relative"] for row in bodies.values()]}
    write(project / "story-face-probe.json", config)
    receipt = {"schemaVersion": 1, "graphSHA256": digest(graph), "chaptersSHA256": digest(chapter_file),
               "meshSHA256": digest(model), "samplerSHA256": digest(sampler), "assets": wanted,
               "facialRoutes": routes}
    if additive_overlays:
        receipt["plankSamplerSHA256"] = digest(plank_sampler)
    write(project / "story-face-source-receipt.json", receipt)
    return receipt


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    names = ("source", "project", "graph", "chapters", "model")
    for name in names:
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--body-morphs", type=Path)
    parser.add_argument("--additive-overlays", action="store_true")
    args = vars(parser.parse_args())
    print(json.dumps(stage(*(args[arg].resolve(strict=True) for arg in names),
                           body_morphs=args["body_morphs"], additive_overlays=args["additive_overlays"])))
