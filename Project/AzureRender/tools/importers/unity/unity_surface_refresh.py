"""Rebuild the surfaces of a published scene from Unity's serialized renderer slots."""
from __future__ import annotations

from collections import defaultdict
from contextlib import contextmanager
from hashlib import sha256
import json
from pathlib import Path

from unity_bound_materials import _document
from unity_environment_program import bundle_source
from unity_material import bind_slot, compile_material, sidecar, surface_document
from unity_mesh import Model
from unity_source import external, local, write_json
from unity_stylized_toon import baked_identity, bind_baked, for_lightmap
from unity_texture_sampling import image_registry


def _file(root, name, suffix):
    if (not isinstance(name, str) or not name.endswith(suffix) or Path(name).name != name
            or ":" in name or "\\" in name or (root / name).is_symlink()
            or (root / name).resolve().parent != root.resolve()):
        raise ValueError("Expected a package-local asset")
    return root / name


def _check(outputs, path, data):
    expected = outputs.get("assets/" + path.name)
    if expected is not None and sha256(data).hexdigest() != expected:
        raise ValueError("Published asset was modified: " + path.name)


def _plan_images(root, files, images):
    for name, identity, raw in files:
        if name in images:
            if images[name] != (identity, raw):
                raise ValueError("Conflicting surface image")
            continue
        target = _file(root, name, Path(name).suffix)
        meta = _file(root, name + ".azmeta", ".azmeta")
        if target.exists() or meta.exists():
            if (not target.is_file() or not meta.is_file() or target.read_bytes() != raw
                    or json.loads(meta.read_bytes()).get("id") != identity):
                raise ValueError("Existing image conflicts with material " + name)
        images[name] = identity, raw


def _templates(compiler, report, images, updates, registry):
    project, root = compiler.project, compiler.output
    indexed = {path: guid for guid, path in project.paths.items()}
    templates, rows = {}, []
    for old in report["materials"]:
        guid = indexed.get(project.root / old["source"])
        if not guid:
            raise ValueError("Missing Unity material source")
        ref = {"guid": guid, "fileID": str(old["fileID"])}
        target, previous = _document(root, old, guid)
        _check(report["outputs"], target, target.read_bytes())
        key = guid, ref["fileID"]
        if key in templates:
            raise ValueError("Duplicate Unity material")
        single, audit = Model(), []
        compile_material(project, single, external(project, ref, "Material"), audit, ref)
        row, = audit
        if row["scaleOffset"] != old["scaleOffset"]:
            raise ValueError("Changed surface UVs require a geometry reimport")
        material, = single.data["materials"]
        if previous["surface"]["materials"][0].get("doubleSided"):
            material["doubleSided"] = True
        doc, files = surface_document(single, registry)
        _plan_images(root, files, images)
        updates[target] = doc
        single.data = dict(doc["surface"], images=[{"uri": name} for name, _, _ in files])
        templates[key] = single, target.stem.removeprefix("material-")
        rows.append(dict(row, asset=old["asset"]))
    return templates, rows


def _sampling_edits(root, report, registry):
    """Validate every existing sidecar before updating any material or image."""
    previous = {name: options for row in report["materials"]
                for name, options in row.get("imageSamplers", {}).items()}
    published = report.get("sourceMaterials", {})
    previous.update(published.get("variantSamplers", {}))
    previous.update(published.get("samplers", {}))
    edits = {}
    for name, requested in registry.items():
        meta = _file(root, name + ".azmeta", ".azmeta")
        if not meta.exists():
            continue
        raw = meta.read_bytes()
        _check(report["outputs"], meta, raw)
        data = json.loads(raw)
        settings = data.get("settings", {})
        if not isinstance(settings, dict):
            raise ValueError("Invalid image settings: " + name)
        actual = settings.get("texture")
        if actual == (requested or None):
            continue
        if "assets/" + meta.name not in report["outputs"] or (actual and actual != previous.get(name)):
            raise ValueError("Refusing to overwrite unowned texture settings: " + name)
        if requested:
            settings["texture"] = requested
        else:
            settings.pop("texture", None)
        edits[meta] = dict(data, settings=settings)
    return edits


def _write_images(root, outputs, images, registry, edits):
    for name, (identity, raw) in images.items():
        target = root / name
        meta = root / (name + ".azmeta")
        if not target.exists():
            target.write_bytes(raw)
            sidecar(target, identity, registry[name])
        elif meta in edits:
            write_json(meta, edits[meta])
        outputs["assets/" + name] = sha256(raw).hexdigest()
        outputs["assets/" + name + ".azmeta"] = sha256(meta.read_bytes()).hexdigest()


@contextmanager
def variant_images(compiler, report):
    """Validate all image views from static and animated variants before publishing them."""
    images = compiler._unity_variant_images = {}
    try:
        yield
    finally:
        del compiler._unity_variant_images
    registry = image_registry(compiler)
    views = {name: registry[name] for name in sorted(images)}
    edits = _sampling_edits(compiler.output, report, views)
    _write_images(compiler.output, report["outputs"], images, views, edits)
    source = report.get("sourceMaterials")
    if source is not None:
        options = {k: v for k, v in views.items() if v and k not in source.get("samplers", {})}
        if options:
            source["variantSamplers"] = options
        else:
            source.pop("variantSamplers", None)


def queue_variant_image(compiler, name, identity, raw):
    """Standalone library clients publish a single image through the same checks."""
    file = [(name, identity, raw)]
    if hasattr(compiler, "_unity_variant_images"):
        _plan_images(compiler.output, file, compiler._unity_variant_images)
    else:
        with variant_images(compiler, {"materials": [], "outputs": {}}):
            _plan_images(compiler.output, file, compiler._unity_variant_images)


def _models(root, report):
    owners, meshes = defaultdict(list), {}
    for row in report["bindings"]:
        name = row["mesh"]
        _file(root, name, ".gltf")
        if meshes.setdefault(name, row["node"]) != row["node"]:
            raise ValueError("Ambiguous Unity mesh resource")
        owners[row["node"]].append(row)
    for plan in report.get("lightmapScenarios", []):
        for variant in plan["variants"]:
            if not variant.get("level"):
                continue
            path = _file(root, variant["level"].removeprefix("assets:/"), ".azurelevel")
            for resource in json.loads(path.read_bytes())["resources"]:
                node = resource["id"]
                if node not in owners:
                    continue
                name = resource["asset"].removeprefix("assets:/")
                if name.startswith("choices-"):  # publish_outfits regenerates combined rigs.
                    continue
                if meshes.setdefault(name, node) != node:
                    raise ValueError("Ambiguous lightmap mesh resource")
    for name, node in meshes.items():
        yield _file(root, name, ".gltf"), node, owners[node]


def _renderer(compiler, row):
    owner = local(compiler.transforms[str(row["transform"])].data["m_GameObject"])
    sources = compiler.components[owner]
    renderer, = [*sources.get("MeshRenderer", ()), *sources.get("SkinnedMeshRenderer", ())]
    return renderer


def _replace(model, index, slots, templates, baked):
    data = model.data
    extra = data["materials"][index]["extras"]
    key = extra["azureSlotId"]
    if key not in slots:
        raise ValueError("Material slot disagrees with Unity renderer")
    single, identity = templates[slots[key]]
    bind_slot(model, single, identity, int(key.removeprefix("unity-slot-")))
    material = data["materials"].pop()
    if "azureLightmap" in extra:
        for_lightmap(material)
        material["extras"]["azureLightmap"] = extra["azureLightmap"]
        baked.add(key)
    data["materials"][index] = material


def _rig_palette(compiler, model, row):
    from unity_animation import hierarchy
    from unity_skin import Palette

    root = row["node"].removeprefix("mesh-")
    if root not in compiler.transforms:
        raise ValueError("Missing source hierarchy for probe anchor")
    layout = Model()
    indices, _ = hierarchy(compiler, layout, root)
    # The original import appends renderer-only nodes after the transform tree.
    # Rebuild the same fileID mapping, including siblings with duplicate names.
    nodes = model.data["nodes"]
    if len(nodes) < len(indices):
        raise ValueError("Incomplete model hierarchy for probe anchor")
    for i, expected in enumerate(layout.data["nodes"]):
        actual = nodes[i]
        children = [j for j in actual.get("children", ()) if j < len(indices)]
        if actual.get("name") != expected["name"] or children != expected.get("children", []):
            raise ValueError("Source hierarchy changed, reimport geometry before refreshing probe anchors")
    return Palette(model, indices)


def _rebind(compiler, doc, bindings, templates, baked):
    model, seen, slots = Model(), set(), {}
    model.data = doc
    palette = None
    for row in bindings:
        source = _renderer(compiler, row)
        renderer = source.data
        references = renderer["m_Materials"]
        for reference in references:
            if hasattr(compiler, "resource_ref"):
                reference = compiler.resource_ref(reference)
            slots[f"unity-slot-{len(slots)}"] = reference.get("guid", ""), local(reference)
        if "meshNode" not in row and len(doc["meshes"]) != 1:
            raise ValueError("Missing renderer node in a multi-mesh resource")
        mesh = doc["nodes"][row["meshNode"]]["mesh"] if "meshNode" in row else 0
        for primitive in doc["meshes"][mesh]["primitives"]:
            if int(renderer.get("m_CastShadows", 1)) == 0:
                primitive.setdefault("extras", {})["azureCastShadows"] = False
            else:
                primitive.get("extras", {}).pop("azureCastShadows", None)
            i = primitive.get("material")
            if i is not None and i not in seen:
                _replace(model, i, slots, templates, baked)
                seen.add(i)
        if "meshNode" in row and local(renderer.get("m_ProbeAnchor")) != "0":
            if palette is None:
                palette = _rig_palette(compiler, model, row)
            parent = palette.indices.get(str(row["transform"]))
            node = row["meshNode"]
            if parent is None or (node != parent and
                                  (node < len(palette.indices) or node not in doc["nodes"][parent].get("children", ()))):
                raise ValueError("Renderer hierarchy changed, reimport geometry before refreshing probe anchors")
            palette._bind_probe_anchor(source, mesh)


def bind_baked_slots(compiler, report, level):
    slots = report.get("sourceMaterials", {}).get("bakedSlots", {})
    originals = {baked_identity(key): key for key in compiler.refreshed_materials}
    for node in level.get("nodes", []):
        baked = slots.get(node.get("resourceId"))
        if baked:
            overrides = node.get("materialSlots", {})
            for slot in baked:
                if overrides.get(slot) in originals:
                    overrides[slot] = originals[overrides[slot]]
            bind_baked(compiler.output, overrides, baked)


def _producer():
    parents = ("unity_surface_refresh", "unity_material", "unity_shaderlab", "unity_liltoon", "unity_stylized_toon",
               "unity_toon_lighting", "unity_stencil", "unity_material_profiles", "unity_animation", "unity_skin",
               "unity_environment_program", "unity_environment_surface", "unity_shader_program", "unity_sky_program",
               "unity_texture_sampling")
    return sha256(b"".join(Path(__file__).with_name(k + ".py").read_bytes() for k in parents)).hexdigest()


def _current(compiler, report, producer):
    saved = report.get("sourceMaterials", {})
    if saved.get("producer") != producer or saved.get("shaderBundle") != bundle_source(compiler.project):
        return False
    project = compiler.project
    for key, digest in saved["inputs"].items():
        if sha256(project.read(project.root / key)).hexdigest() != digest:
            return False
    registry = {}
    for name in saved["published"]:
        path = _file(compiler.output, name, Path(name).suffix)
        _check(report["outputs"], path, path.read_bytes())
        if name.startswith("image-"):
            meta = _file(compiler.output, name + ".azmeta", ".azmeta")
            _check(report["outputs"], meta, meta.read_bytes())
            registry[name] = saved.get("samplers", {}).get(name, {})
    compiler._unity_image_settings = registry
    return True


def refresh_surfaces(compiler, report, *, dry_run=False):
    """Refresh material overrides and embedded model fallbacks as one preflighted batch."""
    project, root = compiler.project, compiler.output
    project.material_profiles = {}
    project.preserve_unity_properties = True
    if hasattr(compiler, "runtime_config"):
        project.runtime_config = compiler.runtime_config
    producer = _producer()
    if _current(compiler, report, producer):
        compiler.refreshed_materials = {Path(row["asset"]).stem.removeprefix("material-")
                                        for row in report["materials"]}
        return report["sourceMaterials"]
    targets = list(_models(root, report))
    images, updates, baked = {}, {}, defaultdict(set)
    registry = {}
    templates, rows = _templates(compiler, report, images, updates, registry)
    sampling_edits = _sampling_edits(root, report, registry)
    for path, node, bindings in targets:
        raw = path.read_bytes()
        _check(report["outputs"], path, raw)
        doc = json.loads(raw)
        _rebind(compiler, doc, bindings, templates, baked[node])
        updates[path] = doc
    summary = {"producer": producer, "models": len(targets), "materials": len(rows), "images": len(images),
               "samplers": {k: v for k, v in sorted(registry.items()) if v},
               "inputs": dict(project.dependencies), "published": sorted([p.name for p in updates] + list(images)),
               "bakedSlots": {k: sorted(v) for k, v in sorted(baked.items()) if v}}
    if bundle_source(project):
        summary["shaderBundle"] = bundle_source(project)
    # A split refresh has not yet visited the equipment master. Retain ownership
    # of its image settings until variant_images validates the new substitutions.
    previous = report.get("sourceMaterials", {}).get("variantSamplers")
    if previous:
        summary["variantSamplers"] = previous
    if dry_run:
        return summary
    outputs = report["outputs"]
    _write_images(root, outputs, images, registry, sampling_edits)
    for path, doc in updates.items():
        write_json(path, doc)
        outputs["assets/" + path.name] = sha256(path.read_bytes()).hexdigest()
    report["materials"] = rows
    report["sourceMaterials"] = summary
    report.setdefault("dependencies", {}).update(project.dependencies)
    compiler._unity_image_settings = registry
    compiler.refreshed_materials = {key for _, key in templates.values()}
    return summary
