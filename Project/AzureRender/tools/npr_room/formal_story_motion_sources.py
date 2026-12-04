"""Associate authored story motion references with source controller and mounted clips."""

from collections import defaultdict
import re


def read_animation_names(source):
    enum = source.split("public enum AnimationType", 1)[1].split("}", 1)[0]
    return {int(number): name for name, number in re.findall(r"(\w+)\s*=\s*(-?\d+)", enum)}


def source_motion_references(chapters):
    known = defaultdict(list)
    for chapter in chapters:
        for row in chapter["commands"]:
            index = row.get("bodyMotion", -1)
            if index >= 0:
                known[index].append({"chapter": chapter["group"], "row": row["row"], "command": row["command"]})
    return known


def index_authored_story_motions(names, chapters, controller, source_layers, native_graph):
    references = source_motion_references(chapters)
    native = {row["name"]: row for row in native_graph["states"]}
    clips, exact, conditioned = {}, defaultdict(list), defaultdict(list)
    for row in source_layers["layers"]["Base Layer"]:
        identity = row["id"]
        state = controller["states"][identity]
        assembly = row["bodyNativeAssembly"]
        if assembly["status"] != "mounted":
            continue
        name = assembly["nativeState"]
        assert native[name]["clip"] == assembly["clipIndex"]
        assert row["clipReference"] == state["m_Motion"]["guid"]
        clip = {"serializedState": identity, "name": state["m_Name"], "sourcePath": row["path"],
                "nativeState": name, "clipIndex": assembly["clipIndex"], "clipReference": row["clipReference"]}
        clips[identity] = clip
        exact[state["m_Name"]].append(clip)

    transitions = controller["stateTransitions"]
    for identity, source in controller["states"].items():
        if identity not in clips:
            continue
        for ref in source["m_Transitions"]:
            transition_id = str(ref["fileID"])
            edge = transitions[transition_id]
            target = str(edge["m_DstState"]["fileID"])
            if target not in clips:
                continue
            for condition in edge["m_Conditions"]:
                if condition["m_ConditionEvent"] != "MotionType" or condition["m_ConditionMode"] != 6:
                    continue
                number = condition["m_EventTreshold"]
                conditioned[number].append({"from": identity, "to": target, "transition": transition_id})

    report = {}
    for number, rows in references.items():
        name = names.get(number)
        documented = exact.get(name, [])
        guards = conditioned.get(number, [])
        identified = documented or list({edge["to"]: clips[edge["to"]] for edge in guards}.values())
        report[str(number)] = {"enum": name, "references": rows, "documentedStates": documented,
                               "integerTransitions": guards, "identifiedStates": identified}
    return report
