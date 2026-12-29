"""Bind timed trips to the actual controller hierarchy and source-selected prop tracks."""
import re

from unity_costume import _body
from unity_departures import _one, _need, _percent
from unity_launch import _code
from unity_motion_weights import motion_weights
from unity_source import local


def destination(table, parameter, key, leaf):
    check = dict(parameter=parameter, op="==", value=table.reference(key)["value"])
    matches = [q["to"] for q in table.graph["transitions"] if q.get("conditions") == [check]
               and q["to"].split("/")[-1] == leaf]
    _need(len(matches) == 1)
    return table.motion(key, matches[0])


def loop_after(table, state):
    edges = [q["to"] for q in table.graph["timeline"] if q["from"] == state and not q.get("conditions")]
    _need(len(edges) == 1 and table.states.get(edges[0], {}).get("loop"))
    return edges[0]


def bind(compiler, ai, config, table, axes, plan):
    project = compiler.project
    catalog = compiler.runtime_config["masterCatalog"]
    spec = catalog["departures"]
    param = config["input"]
    actor = _code(project.read(project.root / catalog["timerSelectors"]["actor"]).decode("utf-8-sig"))

    def component(key):
        name = spec[key]
        field = _one(r"private"+re.escape(name)+r"(\w+);", actor)[1]
        row = compiler.docs[local(ai[field])].data
        path = project.resolve(row["m_Script"])
        _need(path.stem == name and path.suffix == ".cs" and "_actionStateMachine.Add("+field+");" in actor)
        return row, project.read(path).decode("utf-8-sig")

    _, kitchen = component("far")
    seat, source = component("sofa")
    far, sofa = _code(kitchen), _code(source)
    base = _one(r"voidStartComeback\(\)\{base.Owner.HeroineService.ChangeAnimation\("
                r"HeroineService.AnimationType.(\w+)\);}", sofa)[1]
    _need("IsEndAnimation(HeroineService.AnimationType."+base+".ToString())" in far)
    seat_name = _one(r"ChangeAnimation\(HeroineService.AnimationType.(\w+)\);",
                     _body(sofa, "OnEnter", "[^()]*"))[1]
    seat_loop = _one(r'IsCurrentAnimation\("(\w+)"\)', _body(sofa, "OnUpdate"))[1]
    sit = table.motion(seat_name, seat_loop)
    _need(table.states[sit["state"]].get("loop"))
    weights = motion_weights(source, seat, table, param, seat_name, base_state=sit["state"])
    cold, normal = _one(r"\(_isTakeColdDrink\?HeroineService.AnimationType.(\w+):"
                        r"HeroineService.AnimationType.(\w+)\);", far).groups()
    cold_state, normal_state = _one(r'\(_isTakeColdDrink\?"(\w+)":"(\w+)"\);', far).groups()
    go = destination(table, param, normal, normal_state)
    cup = destination(table, param, cold, cold_state)
    reset = float(_one(r"InitFacialAfterDelay\(([\d.]+)f\);", far)[1])
    _need(0 <= reset <= 30)
    styles, motions = {}, {}
    for item in plan["choices"]:
        category = item["category"]
        matches = [(k, axis["variants"]) for k, axis in axes.items()
                   if axis.get("variants", {}).get("category") == category]
        _need(len(matches) == 1)
        role, group = matches[0]
        _need(group["chance"] in plan["rarity"])
        chance = _percent(plan["rarity"][group["chance"]])
        styles[category] = dict(role=role, chance=chance)
        for variant in group["styles"]:
            key = variant["motion"]
            if key not in motions:
                action = destination(table, param, key, key)
                _need(any(q["from"] == go["state"] and q["to"] == action["state"]
                          for q in table.graph["transitions"]))
                motions[key] = dict(action, wait=loop_after(table, action["state"]))
    return dict(base=table.motion(base), sofa=sit, weights=weights, cold=cup, far=go, reset=reset,
                groups=styles, motions=motions)
