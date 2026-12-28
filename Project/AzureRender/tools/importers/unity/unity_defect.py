"""Compile scene effect subscriptions and between-chapter presentation rules."""
from __future__ import annotations

from hashlib import sha256
import re
import struct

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


def room_rules(defect, manager, gate):
    code, game = _code(defect), _code(manager)

    def threshold(name):
        return int(_single(re.findall(r"NextEpisodeNumber==(\d+)f\)\{returnDefectType\."+name+r";\}", code), name))

    def motion(name):
        value = float(_single(re.findall(r"\."+name+r"\.Play\(([\d.]+)f,0f\)", warning), name))
        if not 0 <= value <= 1:
            raise ValueError("Invalid sustained layer strength")
        return value

    first, last = threshold("AlwaysNoise"), threshold("ConnectionLost")
    warning = _single(re.findall(r"voidUseAlwaysNoise\(\)\{([^{}]*)\}", code), "steady noise")
    lost = _single(re.findall(r"voidUseConnectionLost\(\)\{([^{}]*)\}", code), "disconnect")
    if (first >= last or last != gate or ".ActivateGamePlayingDefectAlwaysNoise();" not in warning
            or ".GlitchNoImageDirection.PlayGlitch();" not in lost
            or any("UseDefectAudioEffect();" not in body for body in (warning, lost))):
        raise ValueError("Unsupported between-chapter effects")
    idle = game.partition("caseMainState.Idle:")[2].partition("caseMainState.")[0]
    if ("IsConnectionLost()){_mainState.Value=MainState.EndGameStartDirection;" not in game
            or not re.search(r"IsConnectionLost\(\)&&[\w.]+IsPossibleTalkNextMainEpisode\(\)\)\{"
                             r"[\w.]+StartStory\(ScenarioType.MainScenario,[\w.]+NextEpisodeNumber\);", idle)):
        raise ValueError("Missing connection-state entry and idle rules")
    body = _single(re.findall(r"voidUseDefectAudioEffect\(\)\{([^{}]*)\}", code), "room filters")
    filters = {}
    for name, bus in (("AmbientSE", "interaction"), ("AmbientBGM", "ambient"), ("SE", "system")):
        key = r"\." + name + r'Group\.audioMixer\.SetFloat\("' + name + r'LowpassFreq",(\d+)f\)'
        hz = int(_single(re.findall(key, body), name))
        if not 1 <= hz <= 20000:
            raise ValueError("Unsupported low pass frequency")
        filters[bus] = hz
    return dict(warning=first, lost=last, filters=filters, opacity=motion("MonochromeNoise"),
                unstable=motion("AdjustAllUnstable"))


def interrupted_signal(project, controller, output):
    from unity_scenery import _material
    from unity_stage_media import _script

    source = _code(_script(project, controller))
    feature = _single(re.findall(r"ChangeActiveRenderFeature\(DirectionService\.RenderFeatureType\.(\w+),"
                                 r"ratio!=0f\)", source), "disconnected screen feature")
    if ("SetRatio(playModeRatio);" not in source or "SetRatio(stopModeRatio);" not in source
            or 'Shader.PropertyToID("_Ratio")' not in source):
        raise ValueError("Unsupported screen signal control")
    material = _material(project, controller["_glitchScreenNoImageMaterial"])
    props = material["properties"]
    start, stop = (float(controller[k+"ModeRatio"]) for k in ("play", "stop"))
    floats = {k: float(v) for row in props["m_Floats"] for k, v in row.items()}
    colors = {k: [float(v[ch]) for ch in "rgba"] for row in props["m_Colors"] for k, v in row.items()}
    if not 0 < start <= 1 or stop != floats["_Ratio"] or stop != 0:
        raise ValueError("Invalid disconnected signal ratio")
    textures = {}
    for row in props["m_TexEnvs"]:
        for field, entry in row.items():
            link = entry["m_Texture"]
            if not link.get("guid"):
                continue
            path = project.resolve(link)
            if (path.suffix.lower() != ".png" or not path.is_relative_to(project.assets)
                    or path.stat().st_size > 4 << 20 or local(link) != "2800000" or field in textures):
                raise ValueError("Invalid signal map")
            raw = project.read(path)
            if len(raw) < 33 or not raw.startswith(b"\x89PNG\r\n\x1a\n\0\0\0\rIHDR"):
                raise ValueError("Invalid signal PNG")
            dims = struct.unpack(">II", raw[16:24])
            if min(dims) < 1 or max(dims) > 4096:
                raise ValueError("Unbounded signal texture")
            digest = sha256(raw).hexdigest()
            name = "screen-" + digest[:24] + ".png"
            if output is not None:
                target = output / name
                if target.is_symlink() or (target.exists() and target.read_bytes() != raw):
                    raise ValueError("Conflicting signal texture")
                if not target.exists():
                    with target.open("xb") as stream:
                        stream.write(raw)
            textures[field] = dict(asset="assets:/"+name, path=project.relative(path), guid=link["guid"],
                                   sha256=digest, size=list(dims))
    if not textures or len(textures) > 16:
        raise ValueError("Missing or excessive signal textures")
    return dict(feature=feature, material=material["asset"], shader=material["shaderName"],
                shaderGuid=material["shader"]["guid"], start=start, stop=stop,
                parameters=floats, colors=colors, textures=textures)


def tutorial_entry(source, books, tracks):
    game = _code(source)
    startup = game.partition("caseMainState.EndGameStartDirection:")[2].partition("caseMainState.")[0]
    intro = game.partition("caseMainState.Tutorial1:")[2].partition("caseMainState.")[0]
    ending = game.partition("caseMainState.Tutorial6:")[2].partition("caseMainState.")[0]
    if (not re.search(r"IsFirstLogin\|\|[\w.]+IsNeedTutorial\)\{_mainState.Value=MainState.EndGameStartDirection;",
                      game)
            or "IsNeedTutorial){_mainState.Value=MainState.Tutorial1;" not in startup
            or ".SetRepeat(isrepeat:true);" not in startup or ".SetRepeat(isrepeat:false);" not in ending
            or ".ChangeVolumeRate(0f);" not in startup or "ScenarioReadMode.Auto,isTalkLog:false" not in intro):
        raise ValueError("Unsupported tutorial entry or playback policy")
    kind = _single(re.findall(r"ScenarioTypescenarioType=ScenarioType\.(\w+);", intro), "opening type")
    episode = float(_single(re.findall(r"\.Scenario==scenarioType&&\w+\.EpisodeNumber==([\d.]+)f", intro),
                            "opening episode"))
    chapter = _single((row["id"] for row in books if row["type"] == kind and row["episode"] == episode), kind)
    title = _single(re.findall(r'\.Title=="([^"]+)"', startup), "opening playlist item")
    track = _single((i for i, row in enumerate(tracks, 1) if row["title"] == title), title)
    fade = float(_single(re.findall(r"\.FadeFromCurrentVolume\([\w.]+,([\d.]+)f,1f\);", startup),
                         "opening playback fade"))
    if not 0 <= fade <= 10:
        raise ValueError("Invalid opening fade")
    return dict(chapter=chapter, track=track, fadeMs=round(1000 * fade))


def defect_options(project, docs, service, master, output=None, tracks=None):
    from unity_stage_media import _behaviour, _script
    controller = docs[local(service["_gamePlayingDefectDirection"])].data
    sound = docs[local(controller["_noiseController"])].data
    noise = noise_routes(_script(project, sound), sound, master["interaction"])
    if "episodes" not in master:
        return noise, None
    manager = _behaviour(docs, "_facilityClickHeroine", "_leftUIObjects", "_rightUIObjects")
    source = _script(project, manager)
    room = room_rules(_script(project, controller), source, master["episodes"]["gate"]["episode"])
    if tracks:
        room["tutorial"] = tutorial_entry(source, master["chapters"], tracks)
    screen = docs[local(service["_glitchNoImageDirection"])].data
    room["signal"] = interrupted_signal(project, screen, output)
    return noise, room
