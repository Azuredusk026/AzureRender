"""Apply generic Unity runtime adapters to an existing exported package.

This command keeps the expensive mesh and animation assets intact while
refreshing data-only contracts such as Canvas mounts, decoration defaults and
lighting scenario metadata. It is useful when a managed export slice reaches
the asset write phase before the final report is published.
"""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path

from compile import (Compiler, _load_runtime_config, _publish_material_profile,
                     register_outputs)
from unity_material_profiles import load_profiles
from unity_bound_materials import refresh_materials
from unity_outfits import publish_outfits, published_rigs
from unity_material_tracks import bind_tracks
from unity_music import mount_music
from unity_timers import mount_chimes
from unity_mixer import mount_mixer
from unity_project import export_project_data, presentation_options, publish_settings
from unity_scenarios import scenario_lighting
from unity_source import Project, local, write_json
from unity_ui import compile_canvases
from unity_ui_actions import bind_actions, mount_canvas
from unity_ui_lighting import HUD_LEVEL, publish_lighting
from unity_variants import (apply_decoration_defaults, apply_decoration_state,
                            apply_decoration_gltf_visibility, decoration_manifest,
                            discover_decoration_slots)


def _binding_transforms(compiler, bindings):
    """Recover renderer transforms for reports generated before transform keys."""
    by_asset = {}
    for key, obj in compiler.docs.items():
        if obj.kind not in ("MeshFilter", "SkinnedMeshRenderer"):
            continue
        ref = obj.data.get("m_Mesh")
        if not isinstance(ref, dict) or local(ref) == "0":
            continue
        try:
            resolved = compiler.resource_ref(ref)
            builtin = resolved.get("guid") == "0000000000000000e000000000000000"
            source = compiler.project.relative(obj.path if builtin else compiler.project.resolve(resolved))
        except (KeyError, OSError, ValueError):
            continue
        owner = local(obj.data.get("m_GameObject", {}))
        transform = compiler.owners.get(owner)
        if transform is None:
            continue
        renderer = next(iter(compiler.components.get(owner, {}).get("MeshRenderer", ())), None)
        static_first = None
        if renderer is not None:
            info = renderer.data.get("m_StaticBatchInfo", {})
            if int(info.get("subMeshCount", 0)):
                static_first = int(info.get("firstSubMesh", 0))
        identity = source, local(resolved), resolved["guid"] if builtin else None
        by_asset.setdefault(identity, []).append((static_first, transform))
    for binding in bindings:
        renderer = str(binding.get("renderer", ""))
        if renderer in compiler.transforms:
            binding["transform"] = renderer
            continue
        key = binding.get("source"), str(binding.get("fileID", "")), binding.get("builtin")
        candidates = by_asset.get(key, ())
        if not candidates:
            continue
        first = binding.get("staticBatch", {}).get("first")
        matching = [tr for value, tr in candidates if value == first] or [tr for _, tr in candidates]
        # Repeated instances share their source mesh. A standalone resource
        # carries the original transform even in reports with stale bindings.
        node = str(binding.get("node", ""))
        if binding.get("meshNode") is None and node.startswith("mesh-") and node[5:] in matching:
            binding["transform"] = node[5:]
        elif not binding.get("builtin") and binding.get("transform") not in matching:
            binding["transform"] = matching[0]
    return bindings


def _decoration_binding_visibility(compiler, slots, bindings):
    names = {}
    for key, transform in compiler.transforms.items():
        owner = local(transform.data.get("m_GameObject", {}))
        game_object = compiler.objects.get(owner)
        if game_object is not None:
            names[key] = str(game_object.data.get("m_Name", "")).casefold()
    source_to_choice = {}
    for slot in slots:
        selected = slot.get("default")
        selected_names = set()
        for variant in slot.get("variants", ()):
            root = str(variant.get("root"))
            if root == str(selected):
                selected_names.add(names.get(root, ""))
        for variant in slot.get("variants", ()):
            root = str(variant.get("root"))
            value = root == str(selected) if selected is not None else False
            for transform in [root, *variant.get("descendants", ())]:
                source_to_choice[names.get(str(transform), "")] = value
    for binding in bindings:
        stem = Path(str(binding.get("source", ""))).stem.casefold()
        exact = source_to_choice.get(stem)
        if exact is not None:
            binding["visible"] = bool(exact)
            continue
        matches = [value for name, value in source_to_choice.items()
                   if name and (name in stem or stem in name)]
        if len(matches) == 1:
            binding["visible"] = bool(matches[0])


def _relink_lightmaps(report, levels):
    """Restore the shared catalog references lost when the package was serialized."""
    def identity(group):
        if not group.get("source") or not group.get("fileID"):
            raise ValueError("Missing lightmap scenario identity")
        return group["source"], str(group["fileID"])

    groups = report.get("lightmapScenarios", [])
    owners = {identity(group): group for group in groups}
    if len(owners) != len(groups):
        raise ValueError("Duplicate lightmap scenario owner")

    def original(group):
        key = identity(group)
        if key not in owners:
            raise ValueError("Unknown lightmap scenario " + str(key))
        return owners[key]

    for item in report.get("environment", []):
        if "lightmapScenario" in item:
            item["lightmapScenario"] = original(item["lightmapScenario"])
    for level in levels:
        if "lightmapScenarios" in level:
            level["lightmapScenarios"] = [original(group) for group in level["lightmapScenarios"]]


def _publish_project_data(package, project):
    """Publish the project-level scene, audio and master-data table in assets."""
    manifest = export_project_data(project, package / "assets")
    return {
        "table": "assets:/project-data.azluadata",
        "manifest": "assets:/project-data-manifest.json",
        "startupScene": manifest.get("startupScene"),
        "sceneCount": len(manifest.get("scenes", [])),
        "transitionCount": int(manifest.get("transitionCount", 0)),
        "audioCount": int(manifest.get("audioCount", 0)),
        "masterDataCount": int(manifest.get("masterDataCount", 0)),
    }


def augment_package(package, source, scene, runtime_config, max_asset_bytes=128 * 1024 * 1024, *,
                    scene_cache=None, assembly_cache=None, prepare_only=False, materials_only=False,
                    defer_inventory=False):
    package = Path(package).resolve(strict=True)
    source = Path(source).resolve(strict=True)
    report_path = package / "unity-import.json"
    report = json.loads(report_path.read_text(encoding="utf-8"))
    if report.get("inventoryPending"):
        raise ValueError("Finish the staged inventory before the next assembly")
    if defer_inventory and (materials_only or prepare_only):
        raise ValueError("Only full assembly can stage an inventory")
    config, runtime_hash, config_dir = _load_runtime_config(runtime_config, max_asset_bytes)
    publish_settings(package, config, report, validate_only=True)
    refresh = config.get("refreshBoundMaterials", False)
    if type(refresh) is not bool or ("materialProfiles" in config and not isinstance(config["materialProfiles"], str)):
        raise ValueError("Invalid material input policy")
    source_refresh = refresh and "materialProfiles" not in config
    if materials_only and (not source_refresh or prepare_only):
        raise ValueError("Material-only assembly requires an independent Unity surface refresh")
    project = Project(source, max_asset_bytes)
    profile_descriptor = None
    if isinstance(config.get("materialProfiles"), str):
        profile_path = (config_dir / config["materialProfiles"]).resolve(strict=True)
        if not profile_path.is_file() or profile_path.stat().st_size > max_asset_bytes:
            raise ValueError("Expected a bounded material profile manifest")
        profile_bytes = profile_path.read_bytes()
        profile_hash = hashlib.sha256(profile_bytes).hexdigest()
        profiles = load_profiles(profile_path)
        if hashlib.sha256(profile_path.read_bytes()).hexdigest() != profile_hash:
            raise ValueError("The material profile manifest changed while loading")
        if refresh:
            refresh_materials(project, package / "assets", report["materials"], profiles)
        profile_descriptor = _publish_material_profile(
            package / "assets", profile_path, profile_hash, profiles)
    scene_path = (project.root / scene).resolve(strict=True)
    if scene_cache:
        from unity_input_cache import prime
        if Path(scene_cache).resolve().is_relative_to(package):
            raise ValueError("Keep the scene cache outside the published package")
        prime(project, scene_path, scene_cache)
    compiler = Compiler(project, scene_path, package / "assets")
    compiler.runtime_config = config
    if source_refresh and not prepare_only:
        from unity_surface_refresh import refresh_surfaces
        refresh_surfaces(compiler, report)
        report.pop("materialProfiles", None)
        if materials_only:
            write_json(report_path, report)
            return report
    checkpoint = prepared = None
    if assembly_cache:
        from unity_assembly_input import AssemblyInput
        checkpoint = AssemblyInput(assembly_cache, package, project, {
            "scene": project.relative(scene_path), "runtime": runtime_hash, "materials": profile_descriptor,
            "limit": max_asset_bytes})
        prepared = checkpoint.restore()
    elif prepare_only:
        raise ValueError("Preparing Canvas inputs requires an assembly cache")
    if prepared is None:
        project_data = _publish_project_data(package, project)
    project_table = json.loads((package / "assets" / "project-data.azluadata").read_text(encoding="utf-8"))
    project_value = project_table.get("value", {})
    if prepared is None:
        options = presentation_options(project, config, package / "assets", project_value)
        ui_documents = compile_canvases(
            compiler.docs, package / "assets", compiler.ui_sprite, config.get("uiHiddenNameContains", ()), options)
        if checkpoint:
            checkpoint.record(ui_documents, options, project_data)
    else:
        ui_documents, options, project_data = prepared
    if prepare_only:
        return {"prepared": True, "uiDocuments": ui_documents, "projectData": project_data}
    ui_mount = None
    if ui_documents:
        ui_mount = dict(max(ui_documents, key=lambda row: (int(row.get("controlCount", 0)), str(row.get("id", "")))),
                        role="primary", enabled=True)
    order, active = compiler.hierarchy()
    slots = discover_decoration_slots(compiler.docs, compiler.transforms, compiler.objects,
                                      compiler.children, active)
    apply_decoration_defaults(slots, config)
    bindings = _binding_transforms(compiler, report.get("bindings", []))
    _decoration_binding_visibility(compiler, slots, bindings)
    compiler.bindings = bindings
    compiler.variant_sets = report.get("variantSets", [])
    compiler.lightmap_scenarios = report.get("lightmapScenarios", [])
    from unity_source_scenarios import compile_lighting
    source_lighting = compile_lighting(compiler, refresh_probes=True)
    decoration_rows = decoration_manifest(slots)
    ui_state = None
    if ui_mount:
        controls_path = package / "assets" / Path(ui_mount["controls"].removeprefix("assets:/"))
        controls = json.loads(controls_path.read_text(encoding="utf-8")).get("controls", [])
        ui_state = {
            "source": ui_mount["controls"],
            "visibilityField": "canvasGroupAlpha",
            "interactableField": "canvasGroupInteractable",
            "blocksRaycastsField": "canvasGroupBlocksRaycasts",
            "actionField": "action",
            "controlCount": len(controls),
            "initialVisibilityField": "initiallyVisible",
            "hiddenCount": sum(not row.get("initiallyVisible", True) for row in controls),
            "nonInteractiveCount": sum(not row.get("canvasGroupInteractable", True) for row in controls),
        }
    runtime_adapters = {
        "schemaVersion": 1,
        "kind": "AzureRender.UnityRuntimeAdapters",
        "decorationSlots": decoration_rows,
        "decorationBindings": [binding for binding in bindings if "visible" in binding],
        "uiMounts": [ui_mount] if ui_mount else [],
        "uiState": ui_state,
        "scene": {"id": scene_path.stem, "startup": scene_path.stem},
        "lightingScenarios": [v["name"] for group in compiler.lightmap_scenarios for v in group["variants"]
                              if scenario_lighting(compiler, v["name"]) is not None],
        "sceneFlow": {
            "source": project_data["table"],
            "manifest": project_data["manifest"],
            "startup": project_data["startupScene"],
            "transitions": project_value.get("transitions", []),
        },
        "audio": {"source": project_data["table"], "table": "audio",
                  "routePolicy": "role", "roles": ["music", "ambient", "voice", "sfx"],
                  "count": project_data["audioCount"]},
        "masterData": {"source": project_data["table"], "table": "masterData",
                       "count": project_data["masterDataCount"]},
    }
    if profile_descriptor is not None:
        runtime_adapters["materialProfiles"] = profile_descriptor
    if options and "masterCatalog" in options:
        runtime_adapters["masterCatalog"] = options["masterCatalog"]

    level_map = {}
    for variant_set in report.get("lightmapScenarios", ()):
        for variant in variant_set.get("variants", ()):
            uri = variant.get("level", "")
            if uri:
                level_map[Path(uri.removeprefix("assets:/")).name] = variant.get("name")
    level_nodes, levels = [], {}
    for path in sorted(package.glob("assets/*.azurelevel")):
        if "assets:/" + path.name == HUD_LEVEL or path.name == "lighting-resident.azurelevel":
            continue
        level = json.loads(path.read_text(encoding="utf-8"))
        if level.get("unitySceneFlow") is True:
            continue
        level_nodes.extend(level.get("nodes", ()))
        level["uiDocuments"] = ui_documents
        level["uiMounts"] = [ui_mount] if ui_mount else []
        level["runtimeAdapters"] = "assets:/runtime-adapters.azluadata"
        level["decorationSlots"] = decoration_rows
        # A package may have been compiled before the primary Canvas was
        # selected. Remove stale mounts so the Player cannot bind an arbitrary
        # overlay instead of the deterministic primary HUD.
        for node in level.get("nodes", ()):
            components = node.get("components", {})
            if isinstance(components, dict):
                components.pop("azure.game-ui", None)
                if components.get("azure.script", {}).get("data", {}).get("asset") == "assets:/unity-controls.lua":
                    components.pop("azure.script")
        if ui_mount:
            canvas_transform = compiler.owners.get(str(ui_mount["id"]))
            node = next((row for row in level.get("nodes", ())
                         if row.get("id") == "node-" + str(canvas_transform)), None)
            if node is not None:
                mount_canvas(node, ui_mount)
        if source_refresh:
            from unity_surface_refresh import bind_baked_slots
            bind_baked_slots(compiler, report, level)
        apply_decoration_state(level, slots, bindings)
        mount_music(level["nodes"], options)
        mount_chimes(level["nodes"], options)
        mount_mixer(level["nodes"], options)
        scenario_name = level_map.get(path.name)
        if scenario_name and source_lighting:
            previous = report.get("sourceLighting", {})
            source_lighting.apply(level, scenario_name, previous.get("shadowProjection"), previous.get("skyMaterial"))
        elif scenario_name:
            lighting = scenario_lighting(compiler, scenario_name)
            if lighting is not None:
                level["lightingScenario"] = lighting
                sky = lighting.get("sky", {})
                if "color" in sky:
                    level.setdefault("renderSettings", {})["skyColor"] = sky["color"]
                if "intensity" in sky:
                    level.setdefault("renderSettings", {})["skyIntensity"] = sky["intensity"]
        levels[path] = level

    if source_lighting:
        _relink_lightmaps(report, levels.values())
    apply_decoration_gltf_visibility(package / "assets", slots, bindings, level_nodes,
                                     generated=published_rigs(levels.values()))
    prior_inputs = set(project.dependencies) if source_refresh else set()
    previous_tracks = report.get("runtimeAdapters", {}).get("materialTracks", [])
    tracks = bind_tracks(compiler, bindings, levels.values(), previous_tracks)
    if tracks:
        runtime_adapters["materialTracks"] = tracks
    from unity_surface_refresh import variant_images
    with variant_images(compiler, report):
        outfits = publish_outfits(compiler, slots, bindings, list(levels.values()), ui_mount)
    if outfits:
        runtime_adapters["outfits"] = outfits
    if source_refresh:
        # Variant templates referenced by equipment lazily enter the same import inventory.
        report["materials"].extend(compiler.materials)
        report["sourceMaterials"]["materials"] = len(report["materials"])
        for key in project.dependencies.keys() - prior_inputs:
            report["sourceMaterials"]["inputs"][key] = project.dependencies[key]
        report["dependencies"].update(project.dependencies)

    # Register only after all data-only assets are in place so the fixed
    # package remains relocatable and every newly emitted file has a sidecar.
    project_config = json.loads((package / "project.azureproject").read_text(encoding="utf-8"))
    previous = [key for old in report.get("uiMounts", ()) for key in old.get("actions", ())]
    for path in sorted(package.glob("*.azureproject")):
        descriptor = json.loads(path.read_text(encoding="utf-8"))
        if descriptor["id"] == project_config["id"] and (previous or (ui_mount or {}).get("actions")):
            bind_actions(descriptor, ui_mount, previous)
            write_json(path, descriptor)
    documents = {"assets:/" + path.name: level for path, level in levels.items()}
    from unity_scenery import publish_scenery
    scenery = publish_scenery(compiler, bindings, options, config_dir, ui_mount)
    if scenery:
        from unity_emitters import bind_emitters
        from unity_source_windows import bind_source_surfaces
        bind_emitters(compiler, options, scenery)
        bind_source_surfaces(compiler, options, scenery, lighting=source_lighting, levels=documents.values())
        runtime_adapters["scenery"] = scenery
    resident = publish_lighting(package, report.get("lightmapScenarios", []), documents, options, ui_mount)
    if resident:
        runtime_adapters["residentLighting"] = resident
    for path, level in levels.items():
        write_json(path, level)
    from unity_entry import publish_entry
    launch = publish_entry(package, compiler, scene_path, options, ui_mount)
    if launch:
        runtime_adapters["sceneFlow"] = launch
    write_json(package / "assets" / "runtime-adapters.azluadata", runtime_adapters)
    settings = publish_settings(package, config, report)
    if settings:
        report["projectSettings"] = settings
    report["bindings"] = bindings
    report["uiDocuments"] = ui_documents
    report["uiMounts"] = [ui_mount] if ui_mount else []
    report["uiState"] = ui_state
    report["decorationSlots"] = decoration_rows
    report["runtimeAdapters"] = runtime_adapters
    report["projectData"] = project_data
    report["runtimeConfig"] = {"sha256": runtime_hash}
    if source_lighting:
        report["sourceLighting"] = source_lighting.audit
        report["dependencies"].update(project.dependencies)
    if profile_descriptor is not None:
        report["materialProfiles"] = profile_descriptor
    if defer_inventory:
        report.pop("outputs", None)
        report["inventoryPending"] = project_config["id"]
        write_json(report_path, report)
        return report
    return _publish_inventory(package, report, project_config["id"])


def _publish_inventory(package, report, project_id):
    outputs = register_outputs(package, project_id, 6)
    outputs.pop("unity-import.json", None)
    report["outputs"] = outputs
    report.pop("inventoryPending", None)
    write_json(package / "unity-import.json", report)
    return report


def finish_inventory(package):
    """Resume only a completed assembly of this package. Unregistered assets cannot be launched."""
    package = Path(package).resolve(strict=True)
    report = json.loads((package / "unity-import.json").read_bytes())
    project = json.loads((package / "project.azureproject").read_bytes())
    if report.get("inventoryPending") != project["id"] or "outputs" in report:
        raise ValueError("Expected a staged inventory for this project")
    return _publish_inventory(package, report, project["id"])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path)
    parser.add_argument("project", type=Path)
    parser.add_argument("scene")
    parser.add_argument("runtime_config", type=Path)
    parser.add_argument("--scene-cache", type=Path)
    parser.add_argument("--assembly-cache", type=Path)
    parser.add_argument("--prepare-only", action="store_true")
    parser.add_argument("--materials-only", action="store_true",
                        help="Refresh the Unity mesh surfaces first, then run assembly to republish the levels")
    parser.add_argument("--defer-inventory", action="store_true", help="Stage a separate final registration pass")
    parser.add_argument("--finish-inventory", action="store_true", help="Register a previously staged assembly")
    args = parser.parse_args()
    if args.finish_inventory:
        if args.prepare_only or args.materials_only or args.defer_inventory:
            parser.error("Use a separate final inventory pass")
        result = finish_inventory(args.package)
        print(f"{len(result['outputs'])} package files registered")
        return
    result = augment_package(args.package, args.project, args.scene, args.runtime_config, scene_cache=args.scene_cache,
                             assembly_cache=args.assembly_cache, prepare_only=args.prepare_only,
                             materials_only=args.materials_only, defer_inventory=args.defer_inventory)
    if args.defer_inventory:
        print("Assembly staged. Run --finish-inventory before launch.")
    elif args.materials_only:
        print(f"{result['sourceMaterials']['models']} meshes refreshed. Assembly still required.")
    elif result.get("prepared"):
        print("Canvas inputs prepared. Assembly and publication still required.")
    else:
        print(f"{len(result.get('uiDocuments', []))} UI documents, {len(result.get('bindings', []))} bindings")


if __name__ == "__main__":
    main()
