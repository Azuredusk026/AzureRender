"""Bind optional HUD controls to a single resident set of authored lighting bakes."""
from __future__ import annotations

import json
from pathlib import Path

from unity_source import write_json


HUD_LEVEL = "assets:/lighting-hud.azurelevel"
BAKE_PROJECT = "lighting-primary.azureproject"
MAIN = "project.azureproject"


def _local(root, filename, suffix):
    path = (root / filename).resolve()
    if path.parent != root.resolve() or path.name != filename or path.suffix != suffix:
        raise ValueError("Expected a local lighting package file")
    return path


def _read(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def _catalog(groups):
    rows = [v for group in groups for v in group.get("variants", [])]
    catalog = {v["name"]: v for v in rows}
    if len(catalog) != len(rows):
        raise ValueError("Ambiguous lighting scenarios")
    return catalog


def _update_catalog(groups, primary, lighting):
    for variant in _catalog(groups).values():
        if variant["level"] == primary:
            variant["project"] = BAKE_PROJECT
        if variant["name"] in lighting:
            variant["lightingScenario"] = lighting[variant["name"]]


def _light_receivers(level, rules):
    """Scope a local fill light to the room or to the character in the combined level."""
    if not isinstance(rules, dict):
        raise ValueError("Expected a map of resident light receivers")
    for key, target in rules.items():
        lights = [light for light in level.get("lights", []) if light.get("id") == key]
        if not key or len(lights) != 1 or target not in ("surfaces", "characters"):
            raise ValueError("Expected one known resident light and a receiver group")
        shape = lights[0].setdefault("shape", {})
        shape["receivers"] = {"schemaVersion": 1, "surfaces": target == "surfaces",
                              "characters": target == "characters"}


def _compact_canvas(level):
    """Detach only redundant layout leaves already fully represented by the mounted RML."""
    nodes = {n["id"]: n for n in level["nodes"]}
    children = {}
    pending = []
    for key, row in nodes.items():
        children.setdefault(row.get("parentId"), []).append(key)
        if "azure.game-ui" in row.get("components", {}):
            pending.append(key)
    candidates, visited = set(), set()
    while pending:
        parent = pending.pop()
        if parent in visited:
            continue
        visited.add(parent)
        for key in children.get(parent, ()):
            row = nodes[key]
            if (set(row.get("components", {})) == {"azure.transform"}
                    and row.keys() <= {"id", "name", "parentId", "components"}):
                candidates.add(key)
                pending.append(key)

    def references(value):
        if isinstance(value, dict):
            for part in value.values():
                references(part)
        elif isinstance(value, list):
            for part in value:
                references(part)
        elif isinstance(value, str):
            while value in candidates:
                candidates.remove(value)
                value = nodes[value]["parentId"]

    references({k: v for k, v in level.items() if k != "nodes"})
    for key, row in nodes.items():
        if key not in candidates:
            references(row)
    level["nodes"] = [row for key, row in nodes.items() if key not in candidates]
    return len(candidates)


def _compact_static(level, view):
    """Drop unreachable static draw leaves only in exports controlled solely by this Canvas."""
    nodes = level["nodes"]
    references = set()

    def collect(value):
        if isinstance(value, dict):
            for item in value.values():
                collect(item)
        elif isinstance(value, list):
            for item in value:
                collect(item)
        elif isinstance(value, str):
            references.add(value)

    collect(view)
    collect({k: v for k, v in level.items() if k not in ("nodes", "resources")})
    for node in nodes:
        components = node.get("components", {})
        script = components.get("azure.script")
        if script and script["data"].get("asset") != "assets:/unity-controls.lua":
            return 0
        collect(node.get("parentId"))
        collect(components)
    excluded = {n["id"] for n in nodes if n["id"] not in references and n.get("resourceId")
                and set(n.get("components", {})) == {"azure.renderable"}
                and not _visible(n)}
    keep = [n for n in nodes if n["id"] not in excluded]
    needed = {n.get("resourceId") for n in keep}
    removed = {n.get("resourceId") for n in nodes if n["id"] in excluded} - needed
    level["nodes"] = keep
    level["resources"] = [r for r in level["resources"] if r["id"] not in removed]
    return len(excluded)


def _visible(node):
    return node["components"]["azure.renderable"]["data"].get("visible", True)


def publish_lighting(package, groups, levels, options, mount):
    """Build the HUD entry point while retaining standalone, refreshable sources."""
    names = (options or {}).get("residentLighting")
    if not names:
        return None
    if not isinstance(names, list) or len(names) < 2 or len(set(names)) != len(names):
        raise ValueError("Expected distinct resident lighting scenarios")
    if not mount or not mount.get("table", "").startswith("assets:/"):
        raise ValueError("Resident lighting needs a mounted Canvas table")
    assets = package / "assets"
    table_path = _local(assets, mount["table"].removeprefix("assets:/"), ".azluadata")
    table = _read(table_path)
    view = table["value"]
    buttons = [item["value"] for group in view["menus"] for item in group["items"] if item["op"] == "lighting"]
    catalog = _catalog(groups)
    if sorted(buttons) != sorted(names) or not set(names) <= catalog.keys():
        raise ValueError("Expected exactly one HUD button per known lighting scenario")
    target = _local(assets, HUD_LEVEL.removeprefix("assets:/"), ".azurelevel")
    if target.exists() and not _read(target).get("unityHudLighting"):
        raise ValueError("Resident HUD level already occupied")
    main_path = _local(package, MAIN, ".azureproject")
    main = _read(main_path)
    targets, lighting, bakes = {}, {}, []
    for i, name in enumerate(names):
        variant = catalog[name]
        uri = variant["level"]
        if uri == HUD_LEVEL or uri not in levels or not uri.startswith("assets:/"):
            raise ValueError("Expected an independent lighting source")
        _local(assets, uri.removeprefix("assets:/"), ".azurelevel")
        project = _read(_local(package, variant["project"], ".azureproject"))
        if (project["id"] != main["id"] or project["startupScene"] != uri
                or project.get("renderEnvironment") != main.get("renderEnvironment")):
            raise ValueError("Lighting sources must share a package and reflection")
        bake = levels[uri]
        if bake.get("lightingScenario", {}).get("preset") != name:
            raise ValueError("Lighting scenario does not match its button")
        lighting[name] = bake["lightingScenario"]
        targets[name] = {"index": i, "level": uri}
        bakes.append(bake)

    original = catalog[names[0]]
    primary = original["level"]
    if original["project"] not in (MAIN, BAKE_PROJECT) or main["startupScene"] not in (primary, HUD_LEVEL):
        raise ValueError("Expected the first lighting scenario to be the default project")
    backup = _local(package, BAKE_PROJECT, ".azureproject")
    if backup.exists() and not _read(backup).get("unityHudSource"):
        raise ValueError("Independent lighting descriptor already occupied")
    from bundle_lighting import combine
    resident = combine(bakes)
    _light_receivers(resident, options.get("residentLightReceivers", {}))
    selector = resident["lightingVariants"]["selector"]
    control = next(node for node in resident["nodes"] if node["id"] == selector)
    # The Canvas is the sole owner of the selector. No keyboard cycling script.
    control["components"].pop("azure.script", None)
    surfaces = None
    images = None
    particles = None
    if "skyViews" in options:
        from unity_window_views import install_sky_views
        view["skyViews"] = install_sky_views(resident, options["skyViews"])
        if options.get("windowSurfaces"):
            from unity_window_surfaces import install_surfaces
            surfaces = install_surfaces(assets, resident, options["windowSurfaces"], bakes=bakes, view=view)
        if options.get("windowImages"):
            from unity_window_images import install_window_images
            images = install_window_images(assets, resident, view, options["windowImages"])
        if options.get("windowParticles"):
            from unity_window_particles import install_particles
            particles = install_particles(assets, resident, view, options["windowParticles"])
    else:
        view.pop("skyViews", None)
    collapsed = _compact_canvas(resident) if options.get("compactCanvas") else 0
    inactive = _compact_static(resident, view) if options.get("compactStatic") else 0
    resident["unityHudLighting"] = True
    view["lighting"] = {"selector": selector, "targets": targets}
    _update_catalog(groups, primary, lighting)
    for doc in [*levels.values(), resident]:
        _update_catalog(doc.get("lightmapScenarios", []), primary, lighting)
    write_json(backup, dict(main, startupScene=primary, unityHudSource=True))
    write_json(table_path, table)
    write_json(target, resident)
    write_json(main_path, dict(main, startupScene=HUD_LEVEL))
    return {"project": MAIN, "level": HUD_LEVEL, "selector": selector,
            **({"windowSurfaces": surfaces} if surfaces else {}),
            **({"windowImages": images} if images else {}),
            **({"windowParticles": particles} if particles else {}),
            "variants": names, "collapsedTransforms": collapsed, "inactiveDraws": inactive}
