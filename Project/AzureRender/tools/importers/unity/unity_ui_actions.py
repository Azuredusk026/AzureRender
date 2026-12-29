"""Bind optional Canvas menus to the existing GameUi and Lua action interfaces."""
from __future__ import annotations

import html
from pathlib import Path
import re
import shutil

from unity_source import component, write_json
from unity_music import bind_music
from unity_timers import bind_timers
from unity_timer_presets import bind_switches
from unity_timer_ui import preset_menu
from unity_ui_panels import bind_panels, panel_body
from unity_ui_catalog import bind_catalog
from unity_preferences import assemble_preferences, preference_menu, mount_preferences
from unity_widgets import MenuWriter, shared_styles
from unity_desk import desk_options, calendar_menu
from unity_profile_date import profile_menus, birthday_menu
from unity_inventory_ui import bind_inventory, environment_menu, equipment_menu
from unity_novel import performance, novel_menu, dialogue


def _id(value):
    if not isinstance(value, str) or not re.fullmatch(r"[A-Za-z0-9_-]{1,80}", value):
        raise ValueError("Expected a stable UI source id")
    return "unity-" + value


def _item(control_id, text, action, style=""):
    return (f'<button id="{control_id}" class="unity-choice" data-action="{action}"{style}>'
            f'{html.escape(text)}</button>')


def compile_menus(canvas, output, stem):
    """Emit only configured runtime panels. Hidden layers are absent from hit tests."""
    options = canvas.options
    if not any(options.get(key) for key in ("menus", "switches", "clock", "music", "timers", "panels", "imageSets")):
        return "", {}
    ids = {row["id"] for row in canvas.controls}
    buttons = {row["id"] for row in canvas.controls if row["kind"] == "button"}
    def require(key, choices):
        name = _id(key)
        if name not in choices:
            raise ValueError(f"Unbound UI control {name}")
        return name

    view = {"menus": [], "switches": []}
    canvas.css.append(".modal-covered{display:none;}")
    bind_music(canvas, view, ids, buttons, require)
    bind_timers(canvas, view, ids, buttons, require)
    bind_panels(canvas, view, ids, buttons, require)
    bind_catalog(canvas, view, ids, require)
    assemble_preferences(canvas, view, ids, require)
    desk_options(canvas, view)
    if options.get("mixerGraph"):
        view["mixer"] = options["mixerGraph"]
    bind_inventory(canvas, view)
    if "shelves" in options.get("story", {}):
        view["novel"] = performance(options["master"], options["story"])
        if "storyEffects" in options:
            plan = dict(options["storyEffects"]["plan"])
            if "sharing" in plan:
                plan["sharing"] = require(plan["sharing"], ids)
            view["novel"]["screenEffects"] = plan
        view["novel"]["cover"] = [require(key, ids) for key in options.get("rootChildren", [])]
    menus = list(profile_menus(canvas))
    if any(menu.get("form") for menu in menus):
        shared_styles(canvas)
    if options.get("clock"):
        view["clock"] = {field: require(options["clock"][field], ids) for field in ("date", "time")}
    for switch in options.get("switches", []):
        view["switches"].append({"trigger": require(switch["trigger"], buttons),
                                 "show": [require(k, ids) for k in switch["show"]],
                                 "hide": [require(k, ids) for k in switch["hide"]]})
    bind_switches(view)
    markup = []
    canvas.css.extend([
        ".unity-menu{position:absolute;right:8vw;bottom:11vw;width:17vw;padding:0.8vw;"
        "background-color:#19182ef2;border:1px #c3c6ee88;border-radius:1vw;pointer-events:auto;"
        "color:#f6f5ff;font-size:1.16vw;z-index:10;}",
        ".unity-heading{display:block;min-height:2.2vw;line-height:2.2vw;margin-left:0.45vw;"
        "margin-right:2.35vw;white-space:normal;word-break:break-word;}",
        ".unity-choice{display:block;width:100%;height:2.25vw;margin-top:0.3vw;font-size:1.04vw;"
        "line-height:2.25vw;border-width:0;padding:0;text-align:center;background-color:#454263cc;"
        "color:#fcfaff;border-radius:0.65vw;box-sizing:border-box;pointer-events:auto;"
        "white-space:nowrap;overflow:hidden;text-overflow:ellipsis;}",
        ".unity-choice:hover,.unity-choice.selected{background-color:#68649a;color:#ffffff;}",
        ".unity-choice:active{background-color:#57537d;}",
        ".unity-close{position:absolute;top:0.75vw;right:0.8vw;width:2vw;height:2vw;line-height:2vw;"
        "border-width:0;padding:0;text-align:center;font-size:1.5vw;background-color:#454263;"
        "color:#ffffff;border-radius:1vw;pointer-events:auto;}",
    ])
    fields = set()
    for menu in menus:
        source = str(menu["source"])
        panel = _id(source)
        if source not in canvas.objects or panel in ids:
            raise ValueError(f"Expected an unmounted menu source {panel}")
        ids.add(panel)
        trigger = require(menu["trigger"], buttons)
        title = canvas.text.bind(panel + "-title", menu["title"])
        items = []
        entry = {"id": panel, "trigger": trigger, "items": items}
        if "cover" in menu:
            entry["cover"] = [require(key, ids) for key in menu["cover"]]
        if "alternate" in menu:
            entry["alternate"] = require(menu["alternate"], buttons)
        if "edit" in menu:
            entry["edit"] = require(menu["edit"], ids)
            entry["summary"] = "summary-" + menu["edit"]
            if entry["summary"] not in ids:
                raise ValueError("An editable panel needs a collapsed summary")
        view["menus"].append(entry)
        canvas.controls.append({"id": panel, "source": source, "name": canvas.objects[source].data["m_Name"],
                                "kind": "menu", "initiallyVisible": False, "openButton": trigger})
        if menu.get("form"):
            handlers = {"preferences": preference_menu, "calendar": calendar_menu, "timerPresets": preset_menu,
                        "environment": environment_menu, "equipment": equipment_menu,
                        "birthday": lambda w, spec, caption: birthday_menu(w, spec, caption, menu["messages"]),
                        "novel": lambda w, spec, caption: novel_menu(w, spec, caption, menu["shelf"])}
            if menu["form"] not in handlers or menu.get("items") or menu.get("panel"):
                raise ValueError("Expected a single form renderer")
            markup.append(handlers[menu["form"]](MenuWriter(canvas, ids, entry), view, title))
            continue
        markup.append(f'<div id="{panel}" class="unity-menu" style="display:none">'
                      f'<div id="{panel}-title" class="unity-heading">{html.escape(title)}</div>'
                      f'<button id="{panel}-close" class="unity-close" data-action="ui.close">×</button>')
        body, extra = panel_body(canvas, menu.get("panel"), entry, fields)
        markup.append(body)
        for item in [*menu["items"], *extra]:
            key = _id(item["id"])
            if key in ids:
                raise ValueError(f"Duplicate UI item {key}")
            ids.add(key)
            action = "ui.click:" + key
            items.append({"id": key, "op": item["op"], "value": item["value"]})
            if item["op"] == "menu":
                buttons.add(key)
            canvas.controls.append({"id": key, "source": source, "name": item["id"], "kind": "button",
                                    "initiallyVisible": False, "action": action, "menu": panel})
            style = ' style="display:none"' if item.get("hidden") else ""
            markup.append(_item(key, canvas.text.bind(key, item["label"]), action, style))
        markup.append("</div>")
    if "director" in options:
        w, h = canvas.layout.extent
        key = _id("actor")
        if ("skins" not in view.get("inventory", {}) or "timers" not in view or "mixer" not in view
                or min(w, h) <= 0 or key in ids):
            raise ValueError("Actor input requires a scaled Canvas, equipment, clock and sound services")
        ids.add(key)
        view["actorInput"] = {"trigger": key, "aspect": w / h}
        canvas.controls.append({"id": key, "source": options["director"]["layer"], "name": "actor",
                                "kind": "button", "initiallyVisible": True, "action": "ui.click:" + key})
        canvas.underlay = f'<button id="{key}" data-action="ui.click:{key}"></button>'
    if "novel" in view:
        if "actorInput" not in view:
            raise ValueError("Dialogue requires a mounted actor")
        guide = options["director"].get("invitation", {}).get("guide")
        if guide:
            from unity_action_pool import mount_guide
            markup.append(mount_guide(canvas, guide, view, ids))
            if "panels" in view:
                view["panels"]["groups"].append(view["guide"]["id"])
        markup.append(dialogue(canvas, ids, view))
    if view.get("timers", {}).get("storage") and not any(m.get("form") == "timerPresets" for m in view["menus"]):
        raise ValueError("Unbound timer template form")
    panel_ids = {menu["id"] for menu in view["menus"]}
    triggers = [menu[k] for menu in view["menus"] for k in ("trigger", "alternate") if k in menu]
    if len(triggers) != len(set(triggers)):
        raise ValueError("Menu buttons must have a single owner")
    looks = len(view.get("imageSets", {}).get("choices", []))
    for menu in view["menus"]:
        for item in menu["items"]:
            if item["op"] == "menu" and item["value"] not in panel_ids:
                raise ValueError("Unknown linked menu")
            if item["op"] == "look" and (type(item["value"]) is not int or not 1 <= item["value"] <= looks):
                raise ValueError("Unknown status choice")
    if output is None:
        return "".join(markup), {}
    data = stem + ".azluadata"
    view.update(locale=canvas.text.locale, labels=canvas.text.labels)
    library = stem + ".azlualibs"
    write_json(output / data, {"schemaVersion": 1, "value": view})
    libraries = []
    for name in ("music", "timers", "panels"):
        if name in view:
            shutil.copyfile(Path(__file__).with_name(f"unity_{name}.lua"), output / f"unity-{name}.lua")
            libraries.append(f"assets:/unity-{name}.lua")
    if "account" in view:
        services = ["runtime_progress", "runtime_preferences", "unity_account"]
        if "journal" in view:
            services.extend(["runtime_journal", "unity_desk"])
        if "mixer" in view:
            services.append("runtime_mixer")
        if "inventory" in view:
            services.append("unity_inventory")
            if "skins" in view["inventory"]:
                services.append("runtime_equipment")
        if options.get("scenery"):
            services.append("runtime_scenery")
        if "actorInput" in view:
            services.append("runtime_actor")
        if "novel" in view:
            services.extend(["runtime_novel", "unity_dialogue"])
        for name in services:
            asset = name.replace("_", "-") + ".lua"
            source = Path(__file__).with_name(name + ".lua")
            if name == "runtime_mixer" and view["mixer"].get("score"):
                companion = source.with_name("runtime_score.lua")
                (output / asset).write_bytes(source.read_bytes() + b"\n" + companion.read_bytes())
            elif name == "runtime_actor":
                files = [source]
                if options.get("master", {}).get("departures"):
                    files.append(source.with_name("runtime_departures.lua"))
                if options.get("director", {}).get("cycle"):
                    files.append(source.with_name("runtime_activities.lua"))
                (output / asset).write_bytes(b"\n".join(path.read_bytes() for path in files))
            elif name == "runtime_novel":
                # Keep the optional services in the same library slot as the reader.
                files = [source]
                if options.get("master", {}).get("episodes"):
                    files.append(source.with_name("runtime_episodes.lua"))
                    if options["master"]["episodes"].get("series"):
                        files.append(source.with_name("runtime_special.lua"))
                if options.get("director", {}).get("conversation"):
                    files.append(source.with_name("runtime_conversation.lua"))
                if options.get("directions"):
                    files.append(source.with_name("runtime_direction.lua"))
                if "storyEffects" in options:
                    files.append(source.with_name("runtime_scenario_effects.lua"))
                (output / asset).write_bytes(b"\n".join(path.read_bytes() for path in files))
            else:
                shutil.copyfile(source, output / asset)
            libraries.append("assets:/" + asset)
    tables = [{"name": "canvas", "asset": "assets:/" + data}]
    if "masterCatalog" in options:
        tables.append({"name": "master", "asset": options["masterCatalog"]["table"]})
    write_json(output / library, {"schemaVersion": 2, "libraries": libraries, "tables": tables})
    shutil.copyfile(Path(__file__).with_name("unity_controls.lua"), output / "unity-controls.lua")
    actions = sorted({row["action"] for row in canvas.controls if row.get("action")} | {"ui.close"})
    mount = {"script": "assets:/unity-controls.lua", "librarySet": "assets:/" + library,
             "table": "assets:/" + data, "actions": actions}
    if "storyEffects" in options:
        mount["screenEffects"] = options["storyEffects"]["components"]
    if "preferences" in view:
        mount["presentation"] = [{k: row[k] for k in ("target", "field", "initial")}
                                 for row in view["preferences"]["fields"] if "target" in row]
    return "".join(markup), mount


def bind_actions(project, mount, previous=()):
    """RmlUi pointer actions need registered, keyless InputActions bindings."""
    actions = (mount or {}).get("actions", ())
    if not actions and not previous:
        return
    runtime = project.setdefault("runtime", {"schemaVersion": 1, "systems": []})
    bindings = runtime.setdefault("input", {})
    for key in previous:
        if key not in actions and bindings.get(key) == []:
            del bindings[key]
    for key in actions:
        bindings.setdefault(key, [])


def mount_canvas(node, mount):
    components = node.setdefault("components", {})
    components["azure.game-ui"] = component("azure.game-ui", {"asset": mount["rml"], "enabled": True})
    if mount.get("script"):
        data = {"asset": mount["script"], "librarySet": mount["librarySet"], "enabled": True}
        if components.get("azure.script", {}).get("data", {}).get("asset", data["asset"]) != data["asset"]:
            raise ValueError("A Canvas menu cannot replace another script")
        components["azure.script"] = component("azure.script", data, version=2)
        for kind, layer in mount.get("screenEffects", {}).items():
            if kind in components and components[kind] != layer:
                raise ValueError("Canvas screen effect already has another owner")
            components[kind] = layer
        mount_preferences(node, mount.get("presentation", []))
