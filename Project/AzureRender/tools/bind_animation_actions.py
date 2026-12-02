"""Validate local scene bindings and generate a one-shot graph and input driver."""

import argparse
import copy
import json
import math
from pathlib import Path
import struct


TRACK = (Path(__file__).resolve().parents[1]
         / "assets_public/scene_inspector/assets/prop-event-track.lua")


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def name(value):
    if not isinstance(value, str) or not value.strip() or any(ord(c) < 32 for c in value):
        raise ValueError(f"Expected a nonempty name, got {value!r}")
    return value


def seconds(value, maximum=math.inf):
    if type(value) not in (int, float) or not math.isfinite(value) or not 0 <= value <= maximum:
        raise ValueError(f"Invalid animation time: {value!r}")
    return value


def lua(value):
    if isinstance(value, dict):
        return "{" + ", ".join(f"[{lua(key)}]={lua(item)}" for key, item in value.items()) + "}"
    if isinstance(value, list):
        return "{" + ", ".join(map(lua, value)) + "}"
    return json.dumps(value, ensure_ascii=False)


def model_clips(path):
    if path.suffix.lower() == ".gltf":
        return read_json(path)["animations"]
    if path.suffix.lower() == ".glb":
        with path.open("rb") as stream:
            header = stream.read(20)
            if len(header) == 20:
                magic, version, _, size, kind = struct.unpack("<4sIII4s", header)
                if magic == b"glTF" and version == 2 and kind == b"JSON":
                    return json.loads(stream.read(size))["animations"]
    raise ValueError(f"Expected a glTF animation asset: {path}")


def create_bindings(config, scene, asset_root):
    def animator(node):
        try:
            data = nodes[node]["components"]["azure.animator"]["data"]
        except KeyError as error:
            raise ValueError(f"Missing animator for scene node: {node}") from error
        if not data.get("enabled", True):
            raise ValueError(f"Disabled animator for scene node: {node}")
        return data

    def asset_path(reference):
        reference = name(reference)
        if not reference.startswith("assets:/"):
            raise ValueError(f"Expected a project asset path: {reference}")
        path = (asset_root / reference.removeprefix("assets:/")).resolve()
        if not path.is_relative_to(asset_root):
            raise ValueError(f"Asset path leaves the project: {reference}")
        return path

    def graph(reference):
        if reference not in graphs:
            graphs[reference] = read_json(asset_path(reference))
        return graphs[reference]

    def prop_states(node):
        return {item["name"] for item in graph(animator(node)["asset"])["states"]}

    def bind_requirement(requirement, state):
        if not isinstance(requirement, dict):
            raise ValueError(f"Expected a prop condition for {state}")
        node = name(requirement["node"])
        allowed = requirement["states"]
        if node in actors or not isinstance(allowed, list) or not allowed:
            raise ValueError(f"Expected a prop node and allowed states for action: {state}")
        allowed = [name(value) for value in allowed]
        if len(set(allowed)) != len(allowed) or not set(allowed).issubset(prop_states(node)):
            raise ValueError(f"Invalid required prop state for action: {state} on node {node}")
        return {"node": node, "states": allowed}

    if config["schemaVersion"] != 1:
        raise ValueError("Unsupported action binding version")
    nodes = {node["id"]: node for node in scene["nodes"]}
    graphs = {}
    actors = [name(actor) for actor in config["actors"]]
    if not actors or len(set(actors)) != len(actors):
        raise ValueError("Expected one or more distinct actor nodes")
    idle = name(config["idle"])
    role_graph = animator(actors[0])["asset"]
    for actor in actors:
        data = animator(actor)
        if data["asset"] != role_graph or data.get("locomotion", False) or data.get("state", idle) != idle:
            raise ValueError(f"Actor {actor} must share the fixed-rate graph and idle state")
    output = copy.deepcopy(graph(role_graph))
    if output["schemaVersion"] not in (1, 2, 3, 4):
        raise ValueError(f"Unsupported actor graph version for {role_graph}")
    output["schemaVersion"] = max(output["schemaVersion"], 3)
    timeline = output.setdefault("timeline", [])
    states = {state["name"]: state for state in output["states"]}
    if idle not in states:
        raise ValueError(f"Missing actor idle state: {idle}")
    if any(edge["from"] == idle for edge in timeline):
        raise ValueError(f"Actor idle state must remain available for input: {idle}")

    models = config.get("actorModels", {})
    if models and set(models) != set(actors):
        raise ValueError("Actor model paths must cover exactly the bound actor nodes")
    clips = {actor: model_clips(asset_path(reference)) for actor, reference in models.items()}
    actions, inputs, action_states = [], set(), set()
    for raw in config["actions"]:
        input_name, state = name(raw["input"]), name(raw["state"])
        clip = raw["clip"]
        duration = seconds(raw["afterSeconds"])
        blend = seconds(raw.get("blendSeconds", 0), 10)
        if (input_name in inputs or state == idle or state in action_states or not duration
                or type(clip) is not int or not 0 <= clip <= 0xFFFFFFFF):
            raise ValueError(f"Invalid or duplicate action: {state}")
        expected_clip_name = name(raw["clipName"]) if "clipName" in raw else None
        if expected_clip_name and not clips:
            raise ValueError(f"Clip name checks require actor model paths: {state}")
        for actor, actor_clips in clips.items():
            if clip >= len(actor_clips) or expected_clip_name and actor_clips[clip].get("name") != expected_clip_name:
                raise ValueError(f"Missing or mismatched actor clip: {actor}/{state} at index {clip}")
        inputs.add(input_name)
        action_states.add(state)
        state_data = {"name": state, "clip": clip, "loop": False}
        if state in states:
            if states[state].get("loop", True) or states[state]["clip"] != clip:
                raise ValueError(f"Conflicting actor state: {state}")
        else:
            output["states"].append(state_data)
        if any(existing["from"] == state for collection in (output["transitions"], output.get("branches", []))
               for existing in collection):
            raise ValueError(f"Conflicting conditional transition for actor state: {state}")
        edge = {"from": state, "to": idle, "afterSeconds": duration, "blendSeconds": blend, "publishState": True}
        outgoing = [existing for existing in timeline if existing["from"] == state]
        if outgoing:
            existing, = outgoing
            if existing["to"] != idle or existing["afterSeconds"] != duration or existing.get("startSeconds", 0) != 0:
                raise ValueError(f"Conflicting timeline transition for actor state: {state}")
            existing.update(edge)
        else:
            timeline.append(edge)

        events, previous = [], 0
        for raw_event in raw["events"]:
            target, prop_state = name(raw_event["node"]), name(raw_event["state"])
            time = seconds(raw_event["time"], duration)
            if target in actors or time < previous:
                raise ValueError(f"Invalid target or unordered cue: {state} at {time}")
            target_states = prop_states(target)
            if prop_state not in target_states:
                raise ValueError(f"Missing prop state: {target}/{prop_state}")
            event = {"node": target, "state": prop_state, "time": time}
            if "restart" in raw_event:
                restart = name(raw_event["restart"])
                if restart not in target_states or restart == prop_state:
                    raise ValueError(f"Invalid restart state: {target}/{restart}")
                event["restart"] = restart
            events.append(event)
            previous = time
        if not events:
            raise ValueError(f"Missing prop cues for action: {state}")
        action = {"input": input_name, "state": state, "afterSeconds": duration,
                  "blendSeconds": blend, "events": events}
        if "interrupts" in raw:
            previous_states = raw["interrupts"]
            if not isinstance(previous_states, list) or not previous_states:
                raise ValueError(f"Expected a list of interruptible actions for {state}")
            previous_states = [name(value) for value in previous_states]
            if state in previous_states or len(set(previous_states)) != len(previous_states):
                raise ValueError(f"Invalid interruptible actions for {state}")
            action["interrupts"] = previous_states
        if "requires" in raw:
            requirements = raw["requires"]
            if isinstance(requirements, list):
                conditions = [bind_requirement(item, state) for item in requirements]
                if not conditions or len({item["node"] for item in conditions}) != len(conditions):
                    raise ValueError(f"Expected one or more distinct prop nodes for action: {state}")
                action["requires"] = conditions
            else:
                action["requires"] = bind_requirement(requirements, state)
        actions.append(action)
    if not actions:
        raise ValueError("Expected at least one bound action")
    for action in actions:
        if not set(action.get("interrupts", [])).issubset(action_states):
            raise ValueError(f"Unknown interruptible action for {action['state']}")

    driver = TRACK.read_text(encoding="utf-8") + "\nlocal bound\n"
    driver += f"function init()\n    bound = new_bound_action_player(self, {lua(actors)}, {lua(idle)}, {lua(actions)})\nend\n"
    driver += "function update(delta)\n    bound:update(delta)\nend\n"
    return role_graph, output, driver


def write_bindings(config, scene, asset_root, output):
    reference, graph, script = create_bindings(config, scene, asset_root.resolve())
    output.mkdir()
    (output / "actor-graph.json").write_text(json.dumps(graph, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    (output / "action-driver.lua").write_text(script, encoding="utf-8")
    return reference


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--config", type=Path, required=True)
    parser.add_argument("--scene", type=Path, required=True)
    parser.add_argument("--asset-root", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    try:
        reference = write_bindings(read_json(args.config), read_json(args.scene), args.asset_root, args.output)
    except (KeyError, TypeError, ValueError, OSError) as error:
        parser.exit(1, f"Animation binding error: {error}\n")
    print(f"Actor graph target: {reference}")


if __name__ == "__main__":
    main()
