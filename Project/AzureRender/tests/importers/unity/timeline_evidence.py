"""Replay full automatic chapter paths on the mounted HUD with a native body Animator."""
from collections import Counter, defaultdict
from operator import eq, gt, lt, ne

from catalog_evidence import HERE, literal
from route_evidence import paths
from speech_evidence import native_replay


class TransitionAudit:
    """Explain non-entry samples without counting them as entry hits."""

    def __init__(self, graph, parameter):
        self.parameter = parameter
        self.clips = {s["name"]: s["clip"] for s in graph["states"] if "clip" in s}
        self.timeline, self.rules = defaultdict(list), defaultdict(list)
        for item in graph["timeline"]:
            self.timeline[item["from"]].append(item)
        for item in graph["transitions"]:
            self.rules[item["from"]].append(item)

    def _destination(self, state, target, value):
        ops = {"==": eq, "!=": ne, ">": gt, "<": lt}
        visited = set()
        while state not in visited:
            if state == target or self.clips.get(state) == self.clips[target]:
                return True
            if not state.startswith("@entry/"):
                break
            visited.add(state)
            candidates = [edge["to"] for edge in self.rules[state] if edge.get("conditions") and all(
                c["parameter"] == self.parameter and c["op"] in ops and ops[c["op"]](value, c["value"])
                for c in edge["conditions"])]
            if len(candidates) != 1:
                break
            state = candidates[0]
        return False

    def reason(self, target, state, value, seen, age):
        if not seen or seen[-1] != state or state == target or target in seen or age < 0:
            raise ValueError("Inconsistent state sequence")
        if self.clips.get(state) == self.clips[target]:
            return "sameClip"
        if all(any(edge["to"] == dst for edge in self.timeline[src]) for src, dst in zip([target]+seen, seen)):
            return "continuation"
        for edge in self.timeline[state]:
            if age < edge["afterSeconds"] and self._destination(edge["to"], target, value):
                return "interrupted"
        if len(seen) >= 2:
            exits = [q for q in self.rules[seen[0]] if q["to"] == seen[1] and len(q.get("conditions", [])) == 1]
            for edge in exits:
                test, = edge["conditions"]
                if (test["parameter"] == self.parameter and test["op"] == "!=" and value != test["value"]
                        and all(any(edge["to"] == dst for edge in self.timeline[src])
                                for src, dst in zip(seen[1:], seen[2:]))):
                    return "conditionalExit"
        raise ValueError(f"Unexplained story motion {value}: expected {target}, observed {seen}")


def scenarios(master, novel):
    plan = master["episodes"]
    calendar = plan["calendar"]
    groups = dict(main=plan["main"], special=[i for row in plan["series"] for i in row["chapters"]],
                  window=novel["signals"]["scenery"],
                  calendar=[*[k["index"] for k in calendar["ordered"]], calendar["countdown"]["index"]],
                  tutorial=novel["signals"]["entry"])
    indices = [i for group in groups.values() for i in group]
    if not all(groups.values()) or len(indices) != len(set(indices)):
        raise ValueError("Missing or overlapping episode groups")
    programs = [dict(index=i, **step) for i in indices for step in paths(master["chapters"][i-1], set(), set())]
    if set(indices) != {p["index"] for p in programs}:
        raise ValueError("Unreachable episode")
    return {k: len(v) for k, v in groups.items()}, programs


def restorations(actor, count, rows):
    """The same activity may reselect one of its alternatives, but never a different activity."""
    cycle = actor.get("cycle")
    choices = {}
    groups = {}
    for key in cycle["rest"] if cycle else ("rest",):
        item = cycle["rows"][key] if cycle else {"base": actor["phases"]["rest"]}
        for row in (item["base"], item.get("alternative")):
            if not row:
                continue
            ident = row["value"]
            if ident in choices:
                raise ValueError("Ambiguous activity")
            choices[ident], groups[ident] = row["state"], key
    result = Counter()
    if count != len(rows):
        raise ValueError("Incomplete story exits")
    for before, actual, state in rows:
        if before not in groups or groups[before] != groups.get(actual) or choices[actual] != state:
            raise ValueError(f"Incorrect activity after story {before} -> {actual} {state}")
        result[groups[actual]] += 1
    return dict(result)


def audit(graph, actor, master, programs, result):
    expected = [(master["chapters"][q["index"]-1]["id"], len(q["trace"])) for q in programs]
    records = result["records"]
    if (result["paths"] != len(programs) or [(k, n) for k, _, _, n in records] != expected
            or sum(n for _, n in expected) != result["choices"] or records[0][1] != 0
            or any(a[2] != b[1] for a, b in zip(records, records[1:])) or records[-1][2] != result["frames"]
            or any(first >= last for _, first, last, _ in records)
            or not 0 < result["matched"] == result["moves"] - len(result["missed"])
            or not 0 < result["lines"] <= result["voices"]+result["silent"]):
        raise ValueError("Incomplete automatic episode playback")
    states = {key for action in actor["events"].values() for key in action.get("animator", {}).get("payload", {})}
    if (len(result["payloads"]) != result["shown"] or {s for s, _ in result["payloads"]} != states):
        raise ValueError("Incomplete companion playback")
    transitions = TransitionAudit(graph, actor["input"])
    reasons = []
    for book, frame, want, have, duration, value, trace, age in result["missed"]:
        if not any(k == book and start <= frame <= frame+duration <= end for k, start, end, _ in records):
            raise ValueError("Motion outside recorded route")
        reasons.append(transitions.reason(want, have, value, trace, age))
    clips = [[transitions.clips[row[2]], transitions.clips.get(row[3])] for row in result["missed"]]
    restored = restorations(actor, len(programs), result["exits"])
    return dict(reasons=reasons, counts=dict(Counter(reasons)), clipPairs=clips, restored=restored)


def verify(data, level, tables, library, setup, executable):
    master, canvas = tables["master"], tables["canvas"]
    actor = canvas["actor"]
    node, = [n for n in level["nodes"] if n["id"] == actor["node"]]
    graph = data.load(node["components"]["azure.animator"]["data"]["asset"])
    groups, programs = scenarios(master, canvas["novel"])
    code = setup+"local scenarios="+literal(programs)+"\n"+(HERE/"replay_episode_timeline.lua").read_text("utf8")
    result = native_replay(executable, library, graph, code)
    attribution = audit(graph, actor, master, programs, result)
    return dict(groups=groups, chapters=sum(groups.values()), clockHz=30, **attribution, **result)
