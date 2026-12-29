"""Compile ordered logical gates for source controller states without a motion."""

from tools.npr_room.compile_room_body_states import native_state_id

CONDITIONS = {
    1: (4, "true"),
    2: (4, "false"),
    3: (3, "gt"),
    4: (3, "lt"),
    6: (3, "eq"),
    7: (3, "ne"),
}


def condition_rules(edge, parameters):
    conditions = []
    for condition in edge["m_Conditions"]:
        field = condition["m_ConditionEvent"]
        mode = condition["m_ConditionMode"]
        if mode not in CONDITIONS or field not in parameters:
            raise ValueError(f"Unsupported room gate condition: {field}, mode {mode}")
        kind, operation = CONDITIONS[mode]
        if parameters[field]["m_Type"] != kind:
            raise ValueError(f"Mismatched parameter type on room gate: {field}")
        rule = {"field": field, "operation": operation}
        if kind == 3:
            threshold = condition["m_EventTreshold"]
            if int(threshold) != threshold:
                raise ValueError(f"Fractional integer threshold on room gate: {field}")
            rule["value"] = int(threshold)
        conditions.append(rule)
    return conditions


def by_reference(references, records):
    return ((str(ref["fileID"]), records[str(ref["fileID"])]) for ref in references)


def checked_guard(edge, parameters):
    if edge["m_IsExit"] or edge["m_Mute"] or edge["m_Solo"]:
        raise ValueError("Expected an enabled, direct gate transition")
    rules = condition_rules(edge, parameters)
    if not rules:
        raise ValueError("Expected an explicit condition on a room gate")
    return rules


def compile_room_gates(graph, controller, rows, clips):
    if graph["schemaVersion"] not in (3, 4, 5):
        raise ValueError("Expected a graph with native timelines or named signals")
    layer = next(layer for layer in controller["layers"] if layer["m_Name"] == "Base Layer")
    machines = controller["machines"]
    root = machines[str(layer["m_StateMachine"]["fileID"])]
    states = controller["states"]
    edges = controller["stateTransitions"]
    parameters = {row["m_Name"]: row for row in controller["parameters"]}
    mounted = {row["id"]: row["bodyNativeAssembly"] for row in rows
               if row["bodyNativeAssembly"]["status"] == "mounted"}
    carriers = [row["name"] for row in graph["states"]]
    names = set(carriers)
    if not {value["nativeState"] for value in mounted.values()} <= names:
        raise ValueError("A room gate needs valid visual carrier states")
    signals = list(graph.get("signals", []))
    branches = list(graph.get("branches", []))
    gates = {}
    for row in rows:
        identity = row["id"]
        state = states[identity]
        if state["m_Motion"]["fileID"] != 0:
            continue
        if row["clipReference"] is not None or state["m_StateMachineBehaviours"]:
            raise ValueError("A logical gate has additional source bindings")
        arrivals = []
        for edge_id, edge in by_reference(root["m_AnyStateTransitions"], edges):
            if str(edge["m_DstState"]["fileID"]) == identity:
                arrivals.append({"id": edge_id, "kind": "any", "conditions": checked_guard(edge, parameters)})
        for owner, source in states.items():
            if owner not in mounted:
                continue
            for edge_id, edge in by_reference(source["m_Transitions"], edges):
                if str(edge["m_DstState"]["fileID"]) == identity:
                    arrivals.append({"id": edge_id, "kind": "state", "from": native_state_id(owner),
                                     "conditions": checked_guard(edge, parameters)})
        entry_machines = {key for key, machine in machines.items()
                          if str(machine["m_DefaultState"]["fileID"]) == identity
                          and not machine["m_EntryTransitions"]}
        for edge_id, edge in by_reference(root["m_EntryTransitions"], controller["entryAndMachineTransitions"]):
            if str(edge["m_DstStateMachine"]["fileID"]) in entry_machines:
                arrivals.append({"id": edge_id, "kind": "entry", "conditions": checked_guard(edge, parameters)})
        departures = []
        for edge_id, edge in by_reference(state["m_Transitions"], edges):
            target = str(edge["m_DstState"]["fileID"])
            if (target not in mounted or edge["m_DstStateMachine"]["fileID"] or edge["m_HasExitTime"]
                    or not edge["m_HasFixedDuration"] or edge["m_InterruptionSource"]):
                raise ValueError(f"Unsupported immediate gate departure: {edge_id}")
            destination = mounted[target]["nativeState"]
            signal = "room-body-gate-exit-" + edge_id
            if signal in signals or signal in names:
                raise ValueError(f"Repeated gate departure signal: {edge_id}")
            signals.append(signal)
            departures.append({"id": edge_id, "signal": signal, "target": destination,
                               "conditions": checked_guard(edge, parameters)})
            blend = edge["m_TransitionDuration"]
            start = clips[mounted[target]["clipIndex"]]["seconds"] * edge["m_TransitionOffset"]
            branches.extend({"from": source, "to": destination, "signals": [signal], "once": True,
                             "blendSeconds": blend, "afterSeconds": 0, "startSeconds": start}
                            for source in carriers if source != destination)
        if not arrivals or not departures:
            raise ValueError(f"Unroutable motionless source state: {identity}")
        gates[identity] = {"arrivals": arrivals, "departures": departures}
    return {**graph, "schemaVersion": max(4, graph["schemaVersion"]),
            "signals": signals, "branches": branches}, gates
