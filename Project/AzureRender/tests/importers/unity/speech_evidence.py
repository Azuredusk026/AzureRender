"""Exercise the motion and speech endpoints with the exported Animator event payloads."""
import json

from catalog_evidence import HERE, execute, literal


def events(graph):
    states = {}
    for state in graph["states"]:
        states.setdefault(state["clip"], []).append(state["name"])
    for track in graph["eventTracks"]:
        for event in track["events"]:
            body = [event[k] for k in ("name", "source", "ordinal", "sourceSeconds", "intParameter", "floatParameter")]
            body.extend([event["data"] or "", event["data"] is not None,
                         json.dumps(event["objectReferenceParameter"], separators=(",", ":")), event["messageOptions"]])
            for state in states[track["clip"]]:
                yield [*body, state, event["seconds"], event["seconds"], track["clip"]]


def replay(data, level, tables, library, setup):
    master, actor = tables["master"], tables["canvas"]["actor"]
    owner, = [n for n in level["nodes"] if n["id"] == actor["node"]]
    graph = data.load(owner["components"]["azure.animator"]["data"]["asset"])
    recorded = list(events(graph))
    motions = {k: v["voice"] for k, v in actor["events"].items() if "voice" in v}
    rows = []
    for name, plan in motions.items():
        found = [e for e in recorded if e[0] == name]
        if not found:
            raise ValueError("Missing source event for " + name)
        for index in plan["choices"]:
            book = master["chapters"][index-1]
            voice, = book["rows"]
            data.raw(master["voices"][voice["text"]])
        rows.extend(found)
    if not motions:
        raise ValueError("No compiled motion speech")
    code = setup + "local samples=" + literal(rows) + "\n"
    result = execute(library, code + (HERE / "replay_speech.lua").read_text("utf8"))
    count = sum(len(motions[row[0]]["choices"]) for row in rows)
    if result["plays"] != count or result["suppressed"] != count or result["samples"] != len(rows):
        raise ValueError("Missing speech or overlapping audio")
    return dict(methods=len(motions), choices=sum(len(q["choices"]) for q in motions.values()), **result)
