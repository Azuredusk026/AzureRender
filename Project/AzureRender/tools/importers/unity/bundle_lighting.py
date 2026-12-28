"""Publish a resident lighting project alongside independently loadable bakes."""
from copy import deepcopy
import argparse
import json
from pathlib import Path
from types import SimpleNamespace

from unity_scenarios import scenario_lighting
from unity_source import write_json
from unity_window_views import install_sky_views


def _index(rows):
    result = {row["id"]: row for row in rows}
    if len(result) != len(rows):
        raise ValueError("Duplicate id in a lighting variant")
    return result


def _visible(node):
    return node["components"]["azure.renderable"]["data"].get("visible", True)


def combine(levels, initial=0):
    """Keep animation/script nodes unique. Only static baked draws may need copies."""
    if not 2 <= len(levels) <= 32 or type(initial) is not int or not 0 <= initial < len(levels):
        raise ValueError("Expected 2 to 32 lighting variants and a valid initial index")
    if any("lightingVariants" in doc for doc in levels):
        raise ValueError("Expected independent levels, found a resident lighting table")
    result = deepcopy(levels[initial])
    result.pop("lightingScenario")
    nodes = [_index(doc["nodes"]) for doc in levels]
    resources = [_index(doc["resources"]) for doc in levels]
    if any(row.keys() != nodes[0].keys() for row in nodes) or any(
            row.keys() != resources[0].keys() for row in resources):
        raise ValueError("Lighting variants must share node and resource identities")
    if any(doc.get("lights") != result.get("lights") for doc in levels):
        raise ValueError("Use interiorLights for lamp differences between resident bakes")
    entries = []
    hidden = []
    for doc in levels:
        scenario = deepcopy(doc["lightingScenario"])
        if not {"sky", "mainLight"} <= scenario.keys() or (
                ("characterFill" in scenario) != ("characterFill" in levels[0]["lightingScenario"])):
            raise ValueError("Lighting variants must share sky, main light and optional character fill channels")
        hidden.append(set(scenario["sky"].pop("replaceNodes", [])))
        if any("resourceId" not in nodes[0].get(key, {}) for key in hidden[-1]):
            raise ValueError("Sky replacement requires a renderable node")
        entries.append({"lightingScenario": scenario, "activeNodes": []})
    if len({entry["lightingScenario"]["preset"] for entry in entries}) != len(entries):
        raise ValueError("Duplicate lighting preset")
    changed = {key for key, row in resources[0].items() if any(r[key] != row for r in resources)}
    output = _index(result["nodes"])
    identifiers = set(output) | set(resources[0])

    def reserve(key):
        if key in identifiers:
            raise ValueError(f"Generated lighting id already in use: {key}")
        identifiers.add(key)
        return key

    alternatives = {}
    for key in sorted(changed):
        for i, source in enumerate(resources):
            if i != initial:
                rid = reserve(f"bake-{i}-{key}")
                result["resources"].append(dict(source[key], id=rid))
                alternatives[key, i] = rid
    for key, node in list(output.items()):
        resource = node.get("resourceId")
        different = any(source[key] != node for source in nodes)
        if not different and resource not in changed and not any(key in omit for omit in hidden):
            continue
        if not resource or set(node.get("components", {})) - {"azure.renderable", "azure.transform"}:
            raise ValueError(f"Resident lighting requires static renderers: {key}")
        for source in nodes:
            other = deepcopy(source[key])
            data = other["components"]["azure.renderable"]["data"]
            if "visible" in node["components"]["azure.renderable"]["data"]:
                data["visible"] = _visible(node)
            else:
                data.pop("visible", None)
            if other != node:
                raise ValueError(f"Lighting variant changes more than visibility: {key}")
        for i, source in enumerate(nodes):
            active = key not in hidden[i] and _visible(source[key])
            target = node
            if resource in changed and i != initial:
                target = deepcopy(node)
                target.update(id=reserve(f"draw-{i}-{key}"), resourceId=alternatives[resource, i])
                result["nodes"].append(target)
            if active:
                entries[i]["activeNodes"].append(target["id"])
            target["components"]["azure.renderable"]["data"]["visible"] = (
                i == initial and active if resource in changed else key in entries[initial]["activeNodes"])
    if any(doc.get("irradianceVolume") != result.get("irradianceVolume") for doc in levels):
        grids = []
        for i, (doc, entry) in enumerate(zip(levels, entries)):
            volume = doc.get("irradianceVolume", {})
            unique = [key for key in entry["activeNodes"]
                      if all(key not in other["activeNodes"] for other in entries if other is not entry)]
            if not volume.get("asset") or not unique:
                raise ValueError("Each irradiance grid needs an exclusive visible renderer")
            settings = {k: v for k, v in volume.items() if k not in ("asset", "version")}
            if i and settings != common:
                raise ValueError("Resident irradiance grids require shared sampling settings")
            common = settings
            grids.append({"activationNode": unique[0], "asset": volume["asset"]})
        result["irradianceVolume"] = dict(common, version=4, variants=grids)
    selector = reserve("lighting-control")
    result["nodes"].append({"id": selector, "components": {
        "azure.transform": {"type": "azure.transform", "version": 1, "data": {}},
        "azure.lighting-selector": {"type": "azure.lighting-selector", "version": 1, "data": {"index": initial}},
        "azure.script": {"type": "azure.script", "version": 1,
                         "data": {"asset": "assets:/lighting-cycle.lua", "enabled": True}}}})
    result["lightingVariants"] = {"schemaVersion": 1, "selector": selector, "entries": entries}
    return result


def publish(package, config, names, key):
    """Resolve only descriptors in the supplied export. Leave all original levels intact."""
    def read(path):
        return json.loads(path.read_text(encoding="utf-8-sig"))

    def physical(directory, filename, suffix):
        path = (directory / filename).resolve(strict=True)
        if path.parent != directory.resolve() or path.suffix != suffix:
            raise ValueError("Lighting source must be a local exported file")
        return path

    if type(key) is not int or not 65 <= key <= 90:
        raise ValueError("Select a letter key for the lighting cycle")
    source = read(package / "assets/scene.azurelevel")
    catalog = [v for group in source["lightmapScenarios"] for v in group["variants"]]
    variants = {v["name"]: v for v in catalog}
    if len(variants) != len(catalog) or not set(names) <= variants.keys():
        raise ValueError("Expected distinct known lighting names")
    if any(v["level"] == "assets:/lighting-resident.azurelevel" or
           v["project"] == "lighting-resident.azureproject" for v in catalog):
        raise ValueError("Resident output would overwrite a lighting source")
    compiler = SimpleNamespace(runtime_config=config)
    levels = []
    for name in names:
        variant = variants[name]
        descriptor = read(physical(package, variant["project"], ".azureproject"))
        if not variant["level"].startswith("assets:/") or descriptor["startupScene"] != variant["level"]:
            raise ValueError("Lighting descriptor does not match its level")
        if levels and descriptor.get("renderEnvironment") != project.get("renderEnvironment"):
            raise ValueError("Resident lighting requires a shared global reflection")
        if not levels:
            project = descriptor
        doc = read(physical(package / "assets", variant["level"].removeprefix("assets:/"), ".azurelevel"))
        lighting = scenario_lighting(compiler, name)
        if not lighting or not {"sky", "mainLight"} <= lighting.keys():
            raise ValueError(f"Expected a sky and main light for {name}")
        doc["lightingScenario"] = lighting
        levels.append(doc)
    combined = combine(levels)
    if "skyViews" in config:
        install_sky_views(combined, config["skyViews"])
    runtime = project.setdefault("runtime", {"schemaVersion": 1, "systems": []})
    bindings = runtime.setdefault("input", {})
    if any(key in keys for keys in bindings.values()) or "lighting-cycle" in bindings:
        raise ValueError("Lighting action or key already in use")
    bindings["lighting-cycle"] = [key]
    project["startupScene"] = "assets:/lighting-resident.azurelevel"
    script = ('function update(dt)\n'
              '    if self:pressed("lighting-cycle") then\n'
              '        local index = self:get("azure.lighting-selector", "index")\n'
              f'        self:set("azure.lighting-selector", "index", (index + 1) % {len(levels)})\n'
              '    end\nend\n')
    (package / "assets/lighting-cycle.lua").write_text(script, encoding="utf8")
    write_json(package / "assets/lighting-resident.azurelevel", combined)
    write_json(package / "lighting-resident.azureproject", project)
    return combined


if __name__ == "__main__":
    from compile import register_outputs
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path)
    parser.add_argument("profile", type=Path)
    parser.add_argument("variants", nargs="+")
    parser.add_argument("--key", type=int, default=84)
    parser.add_argument("--sky-views", type=Path, help="Separate sky selector and named procedural views")
    args = parser.parse_args()
    profile = json.loads(args.profile.read_text(encoding="utf-8-sig"))
    if args.sky_views:
        if "skyViews" in profile:
            parser.error("Provide the sky view profile only once")
        profile["skyViews"] = json.loads(args.sky_views.read_text(encoding="utf-8-sig"))
    path = args.package / "unity-import.json"
    report = json.loads(path.read_text(encoding="utf-8-sig"))
    publish(args.package, profile, args.variants, args.key)
    descriptor = json.loads((args.package / "lighting-resident.azureproject").read_text(encoding="utf8"))
    outputs = register_outputs(args.package, descriptor["id"], 4)
    outputs.pop("unity-import.json", None)
    report["outputs"] = outputs
    report["residentLighting"] = {"project": "lighting-resident.azureproject", "variants": args.variants,
                                  "cycleKey": args.key}
    write_json(path, report)
