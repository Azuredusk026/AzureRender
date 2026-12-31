"""Publish a playable project launch path that shares the primary level's resources and save identity."""
from __future__ import annotations

import json
import re

from unity_launch import read_plan, special_finish
from unity_runtime_files import RUNTIME
from unity_source import write_json
from unity_splash import compile_splash
from unity_ui_actions import bind_actions, mount_canvas


ENTRY = "entry.azureproject"
LIB = "assets:/runtime-scene-flow.lua"
SHARED = """
#flow-canvas{position:absolute;left:0;top:0;width:100%;height:100%;z-index:1000;pointer-events:auto;overflow:hidden}
.flow-sprite{position:absolute;left:0;top:0;width:100%;height:100%;pointer-events:none}
"""
AUX = """
html,body{width:100%;height:100%;margin:0;padding:0;overflow:hidden;font-family:Noto Sans CJK SC}
#flow-help{display:none;position:absolute;left:25vw;top:68vh;width:50vw;height:15vh;z-index:1100}
#flow-problem{position:absolute;left:0;top:0;width:100%;font-size:1.65vw;color:#fff;text-align:center}
#flow-help button{position:absolute;top:5vh;width:14vw;height:5vh;background-color:#312f4d;
border:1px #827da7;border-radius:1.25vw;color:#fff;font-size:1.3vw;text-align:center;line-height:5vh}
#flow-help button:hover{background-color:#53466b}
#flow-retry{left:10vw}
#flow-quit{right:10vw}
"""
HELP = ('<div id="flow-help"><div id="flow-problem"></div>'
        '<button id="flow-retry" data-action="ui.click:flow-retry"></button>'
        '<button id="flow-quit" data-action="ui.click:flow-quit"></button></div>')


def _path(assets, uri, suffix):
    name = uri.removeprefix("assets:/")
    result = (assets / name).resolve()
    if not uri.startswith("assets:/") or result.parent != assets.resolve() or name != result.name or result.suffix != suffix:
        raise ValueError("Invalid scene asset reference: " + uri)
    return result


def _read(path):
    return json.loads(path.read_bytes())


def _write(path, text):
    if path.resolve().parent != path.parent.resolve() or path.resolve().name != path.name:
        raise ValueError("Launch file outside package")
    path.write_text(text, encoding="utf8")


def _overlay(assets, splash, mount):
    _, body, base, poses = splash
    shared = SHARED + "\n".join(base)
    for room, name in ((False, "flow-loading"), (True, "flow-room")):
        if room:
            rml = _path(assets, mount["rml"], ".rml").read_text(encoding="utf8")
        else:
            rml = '<rml><head></head><body id="loader" data-action-on-escape="ui.close"></body></rml>'
        if rml.count("</head>") != 1 or rml.count("</body>") != 1 or 'id="flow-canvas"' in rml:
            raise ValueError("Ambiguous Canvas document")
        key = "reveal" if room else "loop"
        widget = f'<div id="flow-canvas" class="{key}-0">{body}</div>'
        link = f'<link type="text/rcss" href="{name}.rcss" />'
        doc = rml.replace("</head>", link + "</head>").replace("</body>", widget + ("" if room else HELP) + "</body>")
        css = [shared, "" if room else AUX]
        for kind, rules in poses.items():
            if (kind in ("reveal", "errorReveal", "exit")) == room:
                css.extend(rules)
        _write(assets / (name + ".rml"), doc)
        _write(assets / (name + ".rcss"), "\n".join(css) + "\n")


def _config(assets, plan, splash, options, mount):
    view = _read(_path(assets, mount["table"], ".azluadata"))["value"]
    locale, = [x for x in view["preferences"]["fields"] if x.get("change") == "locale"]
    catalog, spec = options["master"], options["launchFlow"]
    settings = {k: plan[k] for k in ("minimumSeconds", "finishSeconds", "special") if k in plan}
    settings.update(slot=view["account"]["slot"], language=locale["id"], locale=locale["initial"],
                    states=splash[0]["states"], economy=catalog["economy"],
                    messages={name: catalog["text"][key] for name, key in spec["messages"].items()})
    return settings


def _libraries(assets, options, mount, stage, table):
    if stage == "content":
        libraries = _read(_path(assets, mount["librarySet"], ".azlualibs"))
    else:
        libraries = {"schemaVersion": 2, "libraries": ["assets:/runtime-progress.lua"], "tables": []}
        if stage == "assets":
            libraries["tables"].append({"name": "master", "asset": options["masterCatalog"]["table"]})
    if (LIB in libraries["libraries"] or len(libraries["libraries"]) >= 16
            or any(row["name"] == "flow" for row in libraries["tables"])):
        raise ValueError("Launch service needs one unused library slot and a unique table")
    libraries["libraries"].append(LIB)
    libraries["tables"].append({"name": "flow", "asset": table})
    write_json(assets / ("flow-" + stage + ".azlualibs"), libraries)


def _content(assets, main, mount, library):
    level = _read(_path(assets, main["startupScene"], ".azurelevel"))
    if level.get("unitySceneFlow"):
        raise ValueError("Recursive launch target")
    matches = [n for n in level["nodes"] if n.get("components", {}).get("azure.game-ui", {}).get("data", {}).get(
               "asset") == mount["rml"]]
    if len(matches) != 1:
        raise ValueError("Expected a single playable HUD")
    node = matches[0]["components"]
    script = node["azure.script"]["data"]
    if script.get("asset") != mount["script"] or script.get("librarySet") != mount["librarySet"]:
        raise ValueError("Wrong HUD controller")
    node["azure.game-ui"]["data"]["asset"] = "assets:/flow-room.rml"
    script["librarySet"] = library
    for binding in level.get("uiMounts", []):
        if binding.get("rml") == mount["rml"]:
            binding.update(rml="assets:/flow-room.rml", librarySet=library)
    return level


def scene_document(level, row):
    """Keep source identity separate from AssetDatabase's recursive dependency fields."""
    identity = {key: row[key] for key in ("name", "source", "guid", "buildIndex", "stage")}
    return dict(level, unitySceneFlow=True, unitySource=identity)


def emit(package, plan, splash, options, mount):
    assets, entry = package / "assets", package / ENTRY
    main = _read(package / "project.azureproject")
    rows = plan["levels"]
    for dst in [entry, *(_path(assets, r["asset"], ".azurelevel") for r in rows)]:
        if dst.is_symlink() or (dst.exists() and _read(dst).get("unitySceneFlow") is not True):
            raise ValueError("Launch target already occupied: " + dst.name)
    settings = _config(assets, plan, splash, options, mount)
    content = _content(assets, main, mount, "assets:/flow-content.azlualibs")
    _overlay(assets, splash, mount)
    for lib in ("runtime_scene_flow", "unity_load"):
        source = RUNTIME / (lib + ".lua")
        _write(assets / (lib.replace("_", "-") + ".lua"), source.read_text(encoding="utf8"))
    for i, row in enumerate(rows):
        stage = row["stage"]
        if not re.fullmatch("[a-z]+", stage):
            raise ValueError("Invalid scene stage")
        stem = "assets:/flow-" + stage
        table, library = stem + ".azluadata", stem + ".azlualibs"
        data = dict(settings, stage=stage)
        if stage == "content":
            level = content
        else:
            data["target"] = rows[i+1]["asset"]
            if stage == "assets":
                data["counts"] = {k: len(options["master"][k]) for k in
                                  ("languages", "slots", "skins", "environments", "loops", "chapters")}
            node = {"id": "flow-host", "name": row["name"]}
            mount_canvas(node, {"rml": "assets:/flow-loading.rml", "script": "assets:/unity-load.lua",
                                "librarySet": library})
            level = {"schemaVersion": 1, "id": row["name"], "sceneType": "sample",
                     "resources": [], "nodes": [node], "lights": []}
        write_json(_path(assets, table, ".azluadata"), {"schemaVersion": 1, "value": data})
        _libraries(assets, options, mount, stage, table)
        write_json(_path(assets, row["asset"], ".azurelevel"), scene_document(level, row))
    actions = ["ui.click:flow-retry", "ui.click:flow-quit", "ui.close"]
    bind_actions(main, {"actions": actions})
    write_json(entry, dict(main, startupScene=rows[0]["asset"], unitySceneFlow=True))
    return dict(plan, project=ENTRY, direct="project.azureproject", splash=splash[0])


def publish_entry(package, compiler, source, options, mount):
    if not options or not options.get("launchFlow"):
        return None
    if not mount or "masterCatalog" not in options:
        raise ValueError("Launch flow requires a playable mounted catalog")
    assets, project = compiler.output, compiler.project
    manifest = assets / "project-data-manifest.json"
    if not manifest.is_file():
        from unity_project import export_project_data
        export_project_data(project, assets)
    spec = options["launchFlow"]
    plan, docs = read_plan(project, _read(manifest)["scenes"], spec["sources"], project.relative(source))
    if spec.get("special"):
        text = project.read(project.root / spec["sources"]["entry"]).decode("utf-8-sig")
        plan["special"] = special_finish(text, spec["special"], options["master"]["chapters"])
    splash = compile_splash(project, docs["boot"], spec["splash"], compiler.ui_sprite)
    return bind_manifest(assets, emit(package, plan, splash, options, mount))


def bind_manifest(assets, info):
    """Keep build order for inspection while replacing inferred sequential links with resolved stages."""
    levels = info["levels"]
    bindings = {level["guid"]: level for level in levels}
    links = [{"index": i, "from": src["name"], "to": dst["name"],
              "trigger": "ready-and-finished" if dst["stage"] == "content" else "ready"}
             for i, (src, dst) in enumerate(zip(levels, levels[1:]))]
    for filename in ("project-data-manifest.json", "project-data.azluadata"):
        document = _read(assets / filename)
        data = document.get("value", document)
        for scene in data["scenes"]:
            scene.pop("project", None)
            if scene["guid"] in bindings:
                scene["level"] = bindings[scene["guid"]]["asset"]
        data.update(transitions=links, transitionCount=len(links), startupScene=levels[0]["name"],
                    entryProject=info["project"])
        write_json(assets / filename, document)
    return dict(info, transitions=links, source="assets:/project-data.azluadata",
                manifest="assets:/project-data-manifest.json", startup=levels[0]["name"])
