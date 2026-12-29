"""Resolve optional transfer points from paired object switches and equipment changers."""
import re

from unity_activity_cycle import _check
from unity_costume import _body
from unity_launch import _code


def _only(values, label):
    matches = list(values)
    _check(len(matches) == 1, "carry " + label)
    return matches[0]


def destinations(script, carry, events):
    code = _code(script)
    pickup, reset = carry

    def switches(key):
        body = _body(code, key)
        pairs = re.findall(r"(\w+)\.gameObject.SetActive\((?:value:)?(false|true)\);", body)
        _check(len({k for k, _ in pairs}) == len(pairs) == body.count(".SetActive("), key)
        return dict(pairs)

    start = switches(pickup)
    desk = _only((k for k, v in start.items() if v == "false"), "origin")
    hand = _only((k for k, v in start.items() if v == "true"), "hand")
    clear = switches(reset)
    _check(clear.pop(hand, None) == "false" and clear.pop(desk, None) == "true" and
           set(clear.values()) == {"false"}, "reset")
    paths = {}
    for key in re.findall(r"publicvoid(\w+)\(\)\{", code):
        if key in events and key not in carry:
            body = _body(code, key)
            if any(k+".gameObject.SetActive(" in body for k in clear):
                paths[key] = switches(key)

    def exchange(a, b):
        return _only((k for k, v in paths.items() if v == {a: "false", b: "true"}), a+" to "+b)

    return desk, hand, {k: (exchange(hand, k), exchange(k, hand)) for k in clear}


def bind_sites(assembly, props, config, actions, events, parts):
    project = assembly.compiler.project
    file = project.resolve(props["m_Script"])
    _check(file == project.root / config["objectSource"], "carry source")
    desk, hand, sites = destinations(project.read(file).decode("utf-8-sig"), config["carry"], events)

    def changer(field):
        keys = {q["transform"] for q in parts(assembly, props[field])}
        matches = [job for job in assembly.jobs if job["kind"] == "common" and all(
            len(cells) == 1 and cells[0]["transform"] in keys for cells in job["parts"].values())]
        return _only(matches, field)

    source = changer(desk)
    slot = source["slot"]
    group = assembly.groups[slot]
    _check(changer(hand)["slot"] == slot, "held slot")
    for tag, (place, take) in sites.items():
        job = changer(tag)
        _check(job["slot"] == slot and job["parts"].keys() == source["parts"].keys(), tag)
        key = _only({cells[0]["transform"] for cells in job["parts"].values()}, tag)
        row = assembly.rows[key]
        _check("staticBatch" in row and row.get("meshNode") is None, "stationary surface")
        # Reuse the static placer for this normally transparent changer. Its variants have
        # independent visibility, while skin indices and geometry resources remain shared.
        point = dict(static=[], nodes=[[] for _ in group["keys"]])
        for ident, cells in job["parts"].items():
            part = cells[0]
            _check(part.get("mesh") and part.get("material"), tag)
            pos = group["keys"].index(assembly.skins[ident]["key"])+1
            assembly.static(row, point, pos, part)
        assembly.skipped.append(row["node"])
        point.pop("portable")
        group.setdefault("sites", {})[tag] = point
        actions.setdefault(place, {})["site"] = tag
        actions.setdefault(take, {})["site"] = True
