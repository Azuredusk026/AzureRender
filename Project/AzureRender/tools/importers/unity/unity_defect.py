"""Compile scene effect subscriptions and between-chapter presentation rules."""
from __future__ import annotations

import re

from unity_launch import _code
from unity_source import local


def _single(values, role):
    values = list(values)
    if len(values) != 1:
        raise ValueError("Expected a unique binding for " + role)
    return values[0]


def noise_routes(source, data, sounds):
    code = _code(source)
    outputs = {"Glitch": "glitch", "MonochromeNoise": "noise", "ScreenMove": "move", "BlackOut": "blackout"}
    bindings = re.findall(r"_directionService\.(\w+)\.PowerRatio\.Subscribe\(\(floatratio\)=>\{(.*?)\}\)"
                          r"\.AddTo\(this\);", code)
    if len(bindings) != len(outputs) or {x for x, _ in bindings} != outputs.keys():
        raise ValueError("Unsupported effect power subscriptions")
    result = {}
    for source_name, body in bindings:
        field, call = _single(re.findall(r"floatvolumeRate=ratio\*(\w+);Play(\w+)SE\(volumeRate\);", body),
                              source_name)
        expected = f"Stop{call}SE();"
        if (f"IsAlwaysNoise()){{{expected}}}" not in body or f"if(ratio==0f){{{expected}}}" not in body
                or "if(ratio!=0f)" not in body):
            raise ValueError("Unrecognized noise stop condition")
        play = r"voidPlay" + call + r"SE\([^()]*\)\{_ambientSeService\.Play\(newAmbientSeParam\{([^{}]+)\}\);\}"
        param = _single(re.findall(play, code), call)
        key = _single(re.findall(r"AmbientSeSound=AmbientSeType\.(\w+)", param), call)
        if ("IsAllowsDuplicate=false" not in param or "VolumeRate=volumeRate" not in param
                or f"voidStop{call}SE(){{_ambientSeService.Stop(AmbientSeType.{key});}}" not in code):
            raise ValueError("Inconsistent effect sound pair")
        _single((s for s in sounds if s["key"] == key and s.get("asset")), key)
        ratio = float(data.get(field, -1))
        if not 0 <= ratio <= 10:
            raise ValueError("Invalid effect influence")
        name = outputs[source_name]
        result["azure.screen-"+name] = dict(node="mix-screen-"+name, rate=ratio, sound=key,
                                            field="opacity" if name == "noise" else "ratio")
    return result


def defect_options(project, docs, service, master):
    from unity_stage_media import _script
    controller = docs[local(service["_gamePlayingDefectDirection"])].data
    sound = docs[local(controller["_noiseController"])].data
    return noise_routes(_script(project, sound), sound, master["interaction"])
