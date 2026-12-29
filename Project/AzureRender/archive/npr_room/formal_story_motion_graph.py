"""Project source story motion conditions onto independently mounted body states."""

from collections import defaultdict
import math
import re

from tools.npr_room.build_story_signal_room import CONDITIONS
from tools.npr_room.story_body_timeline import authored_timed_edge


def trigger_methods(source):
    method = source.split("public void ChangeHeroineAnimationForInteger", 1)[1]
    cases = method.split("_animator.SetTrigger", 1)[0].split("return;", 1)[1]
    return set(re.findall(r"case AnimationType\.(\w+):", cases))


class StoryMotionRules:
    def __init__(self, controller, trigger_names):
        self.machines = controller["machines"]
        self.states = controller["states"]
        self.edges = controller["stateTransitions"]
        self.entry_edges = controller["entryAndMachineTransitions"]
        layer, = (item for item in controller["layers"] if item["m_Name"] == "Base Layer")
        self.root = self.identity(layer["m_StateMachine"])
        self.parameters = {row["m_Name"]: row for row in controller["parameters"]}
        self.trigger_names = trigger_names
        self.owner = {self.identity(item["m_State"]): identity
                      for identity, machine in self.machines.items() for item in machine["m_ChildStates"]}
        self.parent = {self.identity(item["m_StateMachine"]): identity
                       for identity, machine in self.machines.items() for item in machine["m_ChildStateMachines"]}

    @staticmethod
    def identity(reference):
        return str(reference["fileID"])

    def active(self, edge, motion, enum):
        if edge["m_Mute"]:
            return False
        for condition in edge["m_Conditions"]:
            field, mode = condition["m_ConditionEvent"], condition["m_ConditionMode"]
            parameter = self.parameters[field]
            threshold = condition["m_EventTreshold"]
            if field == "MotionType" and mode in CONDITIONS and int(threshold) == threshold:
                if not CONDITIONS[mode](motion, int(threshold)):
                    return False
            elif parameter["m_Type"] == 9 and mode == 1:
                if field != enum or field not in self.trigger_names:
                    return False
            elif parameter["m_Type"] == 4 and mode in (1, 2):
                if bool(parameter["m_DefaultBool"]) != (mode == 1):
                    return False
            else:
                raise ValueError(f"Unprojected story condition on {field}: {mode}")
        return True

    def enter(self, machine, motion, enum, seen):
        stage = ("enter", machine)
        if stage in seen:
            return None
        current = self.machines[machine]
        for ref in current["m_EntryTransitions"]:
            edge = self.entry_edges[self.identity(ref)]
            if self.active(edge, motion, enum):
                return self.destination(machine, edge, motion, enum, seen | {stage})
        return self.identity(current["m_DefaultState"])

    def leave(self, machine, motion, enum, seen):
        stage = ("leave", machine)
        if stage in seen:
            return None
        if machine == self.root:
            return self.enter(self.root, motion, enum, seen | {stage})
        outer = self.parent[machine]
        exits = self.machines[outer]["m_StateMachineTransitions"]
        rule = next((row["second"] for row in exits if self.identity(row["first"]) == machine), ())
        for ref in rule:
            edge = self.entry_edges[self.identity(ref)]
            if self.active(edge, motion, enum):
                return self.destination(outer, edge, motion, enum, seen | {stage})
        return self.enter(outer, motion, enum, seen | {stage})

    def destination(self, machine, edge, motion, enum, seen):
        if edge["m_Solo"]:
            return None
        if edge["m_IsExit"]:
            return self.leave(machine, motion, enum, seen)
        if edge["m_DstStateMachine"]["fileID"]:
            return self.enter(self.identity(edge["m_DstStateMachine"]), motion, enum, seen)
        return self.identity(edge["m_DstState"])


def choose_entry(number, report, root):
    choices = report[str(number)]["documentedStates"]
    if len(choices) == 1:
        return choices[0]
    root_path = root + "." + str(report[str(number)]["enum"])
    at_root = [state for state in choices if state["sourcePath"] == root_path]
    if len(at_root) == 1:
        return at_root[0]
    return None


def project_motion_branches(native, source_layers, controller, clip_table, report, trigger_names):
    rules = StoryMotionRules(controller, trigger_names)
    layer = source_layers["layers"]["Base Layer"]
    mounted = {row["id"]: row["bodyNativeAssembly"] for row in layer
               if row["bodyNativeAssembly"]["status"] == "mounted"}
    states = {row["name"]: row for row in native["states"]}
    for identity, record in mounted.items():
        assert states[record["nativeState"]]["clip"] == record["clipIndex"], identity
    graph = {**native, "branches": list(native["branches"]), "signals": list(native["signals"])}
    mappings = {}
    dangling = []
    global_any = tuple(rules.identity(ref) for ref in rules.machines[rules.root]["m_AnyStateTransitions"])
    for number, mapping in sorted(report.items(), key=lambda row: int(row[0])):
        motion = int(number)
        enum = mapping["enum"]
        signal = f"story-motion-{number}"
        pulse = f"{signal}-again" if enum in trigger_names else None
        signals = [signal, pulse] if pulse else [signal]
        graph["signals"].extend(signals)
        entry = choose_entry(number, report, rules.machines[rules.root]["m_Name"])
        if entry is None and mapping["documentedStates"]:
            raise ValueError(f"Unresolved named initial story pose: {number}")
        mappings[number] = {"signal": signal, "pulse": pulse,
                            "entry": entry and entry["nativeState"], "edges": []}
        for identity, source in mounted.items():
            body = rules.states[identity]
            node_machine = rules.owner[identity]
            local_any = (() if node_machine == rules.root else
                         tuple(rules.identity(ref) for ref in rules.machines[node_machine]["m_AnyStateTransitions"]))
            ordinary = tuple(rules.identity(ref) for ref in body["m_Transitions"])
            for edge_id in (*global_any, *local_any, *ordinary):
                edge = rules.edges[edge_id]
                if not rules.active(edge, motion, enum):
                    continue
                target = rules.destination(node_machine, edge, motion, enum, set())
                if (target not in mounted or edge["m_InterruptionSource"]
                        or (target == identity and edge["m_CanTransitionToSelf"])):
                    dangling.append({"from": identity, "to": target, "motion": motion, "edge": edge_id})
                    break
                if target == identity:
                    continue
                if not edge["m_Conditions"] and edge["m_HasExitTime"] and not edge["m_DstStateMachine"]["fileID"] and not edge["m_IsExit"]:
                    # The existing complete body graph already owns unconditional direct exits.
                    continue
                native_source, native_target = source["nativeState"], mounted[target]["nativeState"]
                start_clip = clip_table[str(source["clipIndex"])]
                end_clip = clip_table[str(mounted[target]["clipIndex"])]
                timed = authored_timed_edge(native_source, native_target,
                                            start_clip["seconds"], end_clip["seconds"], edge)
                if not edge["m_HasExitTime"]:
                    timed["afterSeconds"] = 0
                if not edge["m_HasFixedDuration"]:
                    timed["blendSeconds"] *= start_clip["seconds"]
                assert math.isfinite(timed["blendSeconds"]) and 0 <= timed["blendSeconds"] <= 10
                once = any(item["m_ConditionEvent"] in trigger_names for item in edge["m_Conditions"])
                graph["branches"].append({**timed, "signals": signals, "once": once})
                mappings[number]["edges"].append({"id": edge_id, "from": identity, "to": target,
                                                  "timing": timed, "trigger": once})
                break
    return graph, mappings, dangling
