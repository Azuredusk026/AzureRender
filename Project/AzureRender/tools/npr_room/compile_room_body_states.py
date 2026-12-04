"""Add compatible source body states to the Room animation graph."""

import argparse
import json
from math import isclose, isfinite
from pathlib import Path

from tools.npr_room.story_body_timeline import authored_timed_edge


def native_state_id(serialized_id):
    if not isinstance(serialized_id, str) or not serialized_id.isascii() or not serialized_id.isdecimal():
        raise ValueError(f"Expected a serialized state identity: {serialized_id}")
    return "room-body-state-" + serialized_id


def bound_clip(row, clips):
    bindings = {(item["clipIndex"], item["source"], item["sourceSHA256"]) for item in row["mountedClips"]}
    if not bindings:
        return None
    if len(bindings) != 1:
        raise ValueError(f"Conflicting native clips for {row['path']}")
    index, source, digest = next(iter(bindings))
    clip = clips[index]
    if (source != clip["source"] or digest != clip["sourceSHA256"] or not isfinite(clip["seconds"])
            or clip["seconds"] <= 0 or type(clip["loop"]) is not bool or clip["clipIndex"] != index):
        raise ValueError(f"Invalid source clip binding: {row['path']}")
    return clip


def transition_status(edge, target):
    if edge["m_IsExit"] or edge["m_DstStateMachine"]["fileID"]:
        return "machine-or-exit"
    if edge["m_Conditions"]:
        return "source-conditions"
    if not target:
        return "target-clip-pending"
    if (not edge["m_HasExitTime"] or not edge["m_HasFixedDuration"] or edge["m_InterruptionSource"]
            or edge["m_Mute"] or edge["m_Solo"]):
        return "source-transition-settings"
    return "direct-timeline"


def compile_body_states(graph, controller, rows, clips):
    version = graph["schemaVersion"]
    if version not in (1, 2, 3, 4, 5):
        raise ValueError("Unsupported Room animation graph")
    mounted, evidence = {}, {}
    used_names = {row["name"] for row in graph["states"]}
    for row in rows:
        identity = row["id"]
        name = native_state_id(identity)
        if identity in evidence or name in used_names:
            raise ValueError(f"Duplicate body state identity: {identity}")
        state = controller["states"][identity]
        if state["m_Motion"].get("guid") != row["clipReference"]:
            raise ValueError(f"Body state reference changed: {row['path']}")
        clip = bound_clip(row, clips)
        evidence[identity] = {
            "path": row["path"], "clipReference": row["clipReference"], "sourceTransitions": [],
            "sourceBehaviourIds": [str(item["fileID"]) for item in state.get("m_StateMachineBehaviours", ())],
            "status": "clip-pending" if row["clipReference"] else "source-motion-unbound",
        }
        if clip is None:
            continue
        if any(state.get(field) for field in (
                "m_SpeedParameterActive", "m_TimeParameterActive", "m_CycleOffsetParameterActive",
                "m_MirrorParameterActive", "m_CycleOffset", "m_Mirror")):
            evidence[identity]["status"] = "source-state-settings"
            continue
        speed = state["m_Speed"]
        if speed != 1:
            variant = row.get("speedClip")
            if variant is None:
                evidence[identity]["status"] = "source-state-settings"
                continue
            alias = clips[variant["clipIndex"]]
            if (not isfinite(speed) or speed <= 0 or variant["rate"] != speed
                    or variant["sourceClipIndex"] != clip["clipIndex"] or alias["loop"] != clip["loop"]
                    or alias["sourceSHA256"] != clip["sourceSHA256"] or alias["source"] != clip["source"]
                    or alias["clipIndex"] != variant["clipIndex"] or alias["clipIndex"] == clip["clipIndex"]
                    or not isclose(alias["seconds"], clip["seconds"]/speed, abs_tol=1e-6)):
                raise ValueError(f"Invalid constant speed variant: {row['path']}")
            evidence[identity]["speedClip"] = variant
            clip = alias
        mounted[identity] = {"name": name, "clip": clip["clipIndex"], "loop": clip["loop"]}
        evidence[identity].update(status="mounted", nativeState=name, clipIndex=clip["clipIndex"])

    timeline = []
    for identity, result in evidence.items():
        state = controller["states"][identity]
        candidates = []
        for pointer in state["m_Transitions"]:
            edge_id = str(pointer["fileID"])
            edge = controller["stateTransitions"][edge_id]
            target = str(edge["m_DstState"]["fileID"])
            status = (transition_status(edge, mounted.get(target))
                      if identity in mounted else "source-state-unmounted")
            record = {"id": edge_id, "status": status, "source": edge}
            result["sourceTransitions"].append(record)
            if status == "direct-timeline":
                candidates.append((target, record))
        if len(candidates) > 1:
            for _, record in candidates:
                record["status"] = "multiple-source-transitions"
            continue
        for target, record in candidates:
            source_state, target_state = mounted[identity], mounted[target]
            edge = authored_timed_edge(source_state["name"], target_state["name"],
                                       clips[source_state["clip"]]["seconds"], clips[target_state["clip"]]["seconds"],
                                       record["source"])
            if not source_state["loop"] and edge["afterSeconds"] > 0:
                edge["publishState"] = True
            record["native"] = edge
            timeline.append(edge)

    return {**graph, "schemaVersion": max(3, version),
            "states": [*graph["states"], *mounted.values()],
            "timeline": [*graph.get("timeline", []), *timeline]}, evidence


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for argument in ("graph", "controller", "assembly", "clips", "output", "receipt"):
        parser.add_argument("--" + argument, type=Path, required=True)
    paths = parser.parse_args()
    graph, controller, assembly, clips = (
        json.loads(path.read_bytes()) for path in (paths.graph, paths.controller, paths.assembly, paths.clips)
    )
    result, evidence = compile_body_states(graph, controller, assembly["layers"]["Base Layer"],
                                           {int(index): clip for index, clip in clips.items()})
    if paths.output.resolve() == paths.receipt.resolve() or any(path.exists() for path in (paths.output, paths.receipt)):
        raise ValueError("Use new, separate graph and receipt paths")
    for path, document in ((paths.output, result), (paths.receipt, evidence)):
        with path.open("x", encoding="utf-8", newline="\n") as stream:
            json.dump(document, stream, sort_keys=True, separators=(",", ":"))
            stream.write("\n")


if __name__ == "__main__":
    main()
