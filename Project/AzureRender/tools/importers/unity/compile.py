"""Compile a Unity text scene into a relocatable AzureRender project."""
import argparse
from collections import defaultdict
import hashlib
import json
import math
from pathlib import Path
import tempfile
import time
import uuid

import numpy as np

from unity_material import material_slot
from unity_mesh import Model, euler, mesh, position, rotation, vector
from unity_source import DEFAULT_ASSET_BYTES, GUID, Project, component, expand, external, local, write_json
from unity_environment import environment, transform_matrix
from unity_source import Object


def normalize_sky_settings(color, intensity):
    """Fit Unity HDR ambient sky values into bounded engine settings."""
    channels = [max(0.0, float(value)) for value in color]
    peak = max(channels, default=0.0)
    scale = max(0.0, float(intensity))
    if peak > 1.0:
        channels = [value / peak for value in channels]
        scale *= peak
    return channels, min(scale, 32.0)


def normalize_transform_scale(scale):
    """Keep Unity zero-scale placeholders within the engine transform contract."""
    result = []
    for value in scale:
        number = float(value)
        if not math.isfinite(number):
            raise ValueError("Transform scale must be finite")
        if abs(number) < .001:
            number = .001 if number >= 0 else -.001
        result.append(number)
    return result


class Compiler:
    def __init__(self, project, path, output):
        self.project, self.output = project, output
        self.docs = expand(project, path)
        self.components, self.children = defaultdict(dict), defaultdict(list)
        self.objects, self.transforms, self.owners = {}, {}, {}
        self.nodes, self.resources, self.lights = [], [], []
        self.materials, self.bindings, self.environment, self.controllers = [], [], [], []
        self.controller_coverage = []
        self.lightmaps = {}
        self.lightmap_scenarios = []
        self.external_prefabs = []
        self.batches = {}
        self.volume_colliders = set()
        self.settings = {"sceneLighting": True, "platform": False, "stylized": False}
        self._collect_external_prefabs()
        for key, obj in self.docs.items():
            if obj.kind == "GameObject":
                self.objects[key] = obj
            elif obj.kind in ("Transform", "RectTransform"):
                owner = local(obj.data["m_GameObject"])
                if owner in self.owners:
                    raise ValueError("Multiple transforms for one GameObject")
                self.owners[owner], self.transforms[key] = key, obj
                self.children[local(obj.data.get("m_Father"))].append(key)
            elif "m_GameObject" in obj.data:
                owner = local(obj.data["m_GameObject"])
                self.components[owner].setdefault(obj.kind, []).append(obj)

    def _collect_external_prefabs(self):
        """Index prefab GUID references that are authored outside the scene tree.

        Prefab instances are expanded into nodes by ``expand``. Direct references
        held by content components still need a relocatable source entry so an
        exported project can inspect or load the referenced asset later. The
        scan is deliberately limited to GUIDs whose indexed source path is a
        prefab, avoiding a second full asset import pass.
        """
        entries = {}

        def visit(value):
            if isinstance(value, list):
                for item in value:
                    visit(item)
            elif isinstance(value, dict):
                guid = value.get("guid")
                if guid:
                    path = self.project.paths.get(str(guid).lower())
                    if path is not None and path.suffix.lower() == ".prefab":
                        key = (path, local(value))
                        entries.setdefault(key, path)
                for item in value.values():
                    visit(item)

        for obj in self.docs.values():
            visit(obj.data)
        for path, file_id in sorted(entries, key=lambda item: (str(item[0]), item[1])):
            raw = self.project.read(path)
            name = "prefab-" + hashlib.sha256(raw).hexdigest()[:20] + ".unityprefab"
            destination = self.output / name
            if not destination.exists():
                destination.write_bytes(raw)
            self.external_prefabs.append({"source": self.project.relative(path),
                                          "fileID": file_id, "asset": "assets:/" + name})

    def hierarchy(self):
        stack = [(key, "", True) for key in reversed(self.children["0"])]
        order, active = [], {}
        while stack:
            key, parent, enabled = stack.pop()
            if key in active:
                raise ValueError("Cyclic or duplicated transform")
            obj = self.transforms[key]
            go = self.objects[local(obj.data["m_GameObject"])]
            active[key] = enabled and go.data.get("m_IsActive", "1") != "0"
            order.append((key, parent, go))
            stack.extend((ch, key, active[key]) for ch in reversed(self.children[key]))
        if len(order) != len(self.transforms) or len(order) != len(self.objects):
            raise ValueError("Orphaned or cyclic GameObject hierarchy")
        return order, active

    def lighting(self, obj, node, active):
        data = obj.data
        kind = {"0": "spot", "1": "directional", "2": "point"}.get(data.get("m_Type", "2"))
        if not kind:
            self.project.warning(obj, "m_Type", "unsupported-light-type")
            return
        shape = {"type": kind, "direction": [0, 0, -1]}
        if kind == "spot":
            shape.update(outerCone=math.radians(float(data.get("m_SpotAngle", 30)))*.5,
                         innerCone=math.radians(float(data.get("m_InnerSpotAngle", 0)))*.5)
        self.lights.append({"id": node["id"] + "-light-" + obj.source_id, "nodeId": node["id"],
                            "color": vector(data.get("m_Color", {}), "rgb", [1]*3),
                            "intensity": float(data.get("m_Intensity", 1)), "radius": float(data.get("m_Range", 10)),
                            "enabled": active and data.get("m_Enabled", "1") != "0", "shape": shape})

    def resource_ref(self, ref):
        if "guid" in ref or local(ref) == "0":
            return ref
        embedded = self.docs.get(local(ref))
        if embedded is None:
            raise ValueError("Unresolved embedded asset fileID " + local(ref))
        return self.project.reference(embedded)

    def render_model(self, key, obj, renderer, active):
        sources = self.project
        model = Model()
        if "m_Mesh" not in obj.data or local(obj.data["m_Mesh"]) == "0":
            sources.warning(obj, "m_Mesh", "unassigned-mesh")
            return
        ref = self.resource_ref(obj.data["m_Mesh"])
        if ref.get("guid") == "0000000000000000e000000000000000":
            mesh_obj = Object("BuiltinMesh", {"m_Name": "Primitive " + local(ref)}, obj.path, local(ref))
        else:
            mesh_obj = external(sources, ref, "Mesh")
        slots = [material_slot(self, model, self.resource_ref(ref), slot) for slot, ref in enumerate(renderer.data.get("m_Materials", []))]
        materials = [index for index, _ in slots]
        overrides = dict(binding for _, binding in slots if binding is not None)
        batch = None
        info = renderer.data.get("m_StaticBatchInfo", {})
        count = int(info.get("subMeshCount", 0))
        if count:
            root = local(renderer.data.get("m_StaticBatchRoot"))
            world = transform_matrix(self, root)
            try:
                to_local = np.linalg.solve(transform_matrix(self, key), world)
            except np.linalg.LinAlgError as error:
                raise ValueError("Singular static batch transform " + key) from error
            batch = int(info["firstSubMesh"]), count, to_local
        try:
            shape_names = mesh(model, mesh_obj, materials, lambda field, why: sources.warning(mesh_obj, field, why),
                               batch=batch, cache=self.batches)
        except ValueError as error:
            raise ValueError(f"{sources.relative(mesh_obj.path)}#{mesh_obj.source_id} renderer {key}: {error}") from error
        from unity_material import lightmap
        baked = lightmap(self, model, renderer)
        from unity_animation import bind
        root, animator = bind(self, key, model, renderer, mesh_obj, shape_names)
        data = model.finish()
        filename = f"mesh-{key}.gltf"
        write_json(self.output / filename, data)
        resource = f"mesh-{key}"
        self.resources.append({"id": resource, "asset": "assets:/" + filename})
        components = {"azure.renderable": component("azure.renderable",
                      {"visible": active and renderer.data.get("m_Enabled", "1") != "0"})}
        if animator:
            components["azure.animator"] = animator
        self.nodes.append({"id": resource, "parentId": "node-" + root, "name": mesh_obj.data.get("m_Name", resource),
                           "resourceId": resource, "materialSlots": overrides, "components": components})
        self.bindings.append({"node": resource, "source": sources.relative(mesh_obj.path), "fileID": mesh_obj.source_id,
                              "mesh": filename, "materialSlots": len(materials), "morphs": shape_names,
                              "skin": bool(data.get("skins")), "clips": len(data.get("animations", []))})
        if batch:
            self.bindings[-1]["staticBatch"] = {"first": batch[0], "count": count}
        if mesh_obj.kind == "BuiltinMesh":
            self.bindings[-1]["builtin"] = ref["guid"]
        if baked:
            self.environment.append({"node": resource, "lightmap": baked})

    def level(self, scene):
        order, active = self.hierarchy()
        supported = {"GameObject", "Transform", "RectTransform", "Camera", "Light", "MeshFilter", "MeshRenderer",
                     "SkinnedMeshRenderer", "Animator", "SceneRoots", "RenderSettings",
                     "Mesh", "Material", "Texture2D", "AnimationClip", "AnimatorController", "AvatarMask"}
        env = {"LightmapSettings", "LightingSettings", "LightingDataAsset", "ReflectionProbe", "LightProbeGroup", "LightProbes"}
        bindings = environment(self, active)
        for obj in self.docs.values():
            if obj.kind == "RenderSettings":
                if "m_AmbientSkyColor" in obj.data:
                    sky_color, sky_intensity = normalize_sky_settings(
                        vector(obj.data["m_AmbientSkyColor"], "rgb"),
                        obj.data.get("m_AmbientIntensity", 1),
                    )
                    self.settings.update(skyMode=2, skyColor=sky_color,
                                         skyIntensity=sky_intensity)
                self.environment.append({"type": obj.kind, "source": self.project.relative(obj.path),
                                         "fileID": obj.source_id, "settings": obj.data})
            elif obj.kind == "RectTransform" and ("m_AnchorMin" in obj.data or "m_AnchoredPosition" in obj.data):
                self.project.warning(obj, "m_AnchorMin", "canvas-layout-requires-UI-adapter")
            elif obj.kind in env or (obj.kind == "MonoBehaviour" and ("sharedProfile" in obj.data or "m_SharedProfile" in obj.data)):
                continue
            elif (obj.kind not in supported
                  and not (obj.kind == "MonoBehaviour" and
                           ("blendableLightmaps" in obj.data or "m_BlendableLightmaps" in obj.data
                            or "lightingScenario" in obj.data))
                  and id(obj) not in self.volume_colliders):
                self.project.warning(obj, obj.kind, "unsupported-component")
        for key, parent, go in order:
            tr = self.transforms[key].data
            local_data = {"translation": position(tr.get("m_LocalPosition", {})),
                          "rotation": euler(rotation(tr.get("m_LocalRotation", {}))),
                          "scale": normalize_transform_scale(vector(tr.get("m_LocalScale", {}), "xyz", [1]*3))}
            components = {"azure.transform": component("azure.transform", local_data)}
            node = {"id": "node-"+key, "name": go.data.get("m_Name", key), "components": components}
            if parent:
                node["parentId"] = "node-"+parent
            self.nodes.append(node)
            parts = self.components[local(tr["m_GameObject"])]
            for camera in parts.get("Camera", []):
                data = camera.data
                props = {"enabled": active[key] and data.get("m_Enabled", "1") != "0",
                         "fieldOfView": float(data.get("field of view", 60)),
                         "nearPlane": float(data.get("near clip plane", .3)),
                         "farPlane": float(data.get("far clip plane", 1000)),
                         "orthographic": data.get("orthographic", "0") == "1",
                         "orthographicHeight": 2*float(data.get("orthographic size", 5))}
                components["azure.camera"] = component("azure.camera", props, 2)
            for light in parts.get("Light", []):
                self.lighting(light, node, active[key])
            if parts.get("MeshRenderer") and parts.get("MeshFilter"):
                self.render_model(key, parts["MeshFilter"][0], parts["MeshRenderer"][0], active[key])
            for renderer in parts.get("SkinnedMeshRenderer", []):
                self.render_model(key, renderer, renderer, active[key])
        return {"schemaVersion": 1, "id": scene.stem, "sceneType": "sample", "resources": self.resources,
                "renderSettings": self.settings, "nodes": self.nodes, "lights": self.lights,
                "externalPrefabs": self.external_prefabs, **bindings}


def compile_project(source, scene, output, strict=False, max_asset_bytes=DEFAULT_ASSET_BYTES, *, material_profiles=None):
    project = Project(source, max_asset_bytes)
    project.strict = strict
    if material_profiles is not None:
        from unity_material_profiles import load_profiles
        profile_path = Path(material_profiles).resolve(strict=True)
        if not profile_path.is_file() or profile_path.stat().st_size > max_asset_bytes:
            raise ValueError("Expected a bounded material profile manifest")
        profile_hash = hashlib.sha256(profile_path.read_bytes()).hexdigest()
        project.material_profiles = load_profiles(profile_path)
        if hashlib.sha256(profile_path.read_bytes()).hexdigest() != profile_hash:
            raise ValueError("The material profile manifest changed while loading")
    path = (project.root / scene).resolve()
    project.relative(path)
    if path.suffix not in (".unity", ".prefab"):
        raise ValueError("Select a .unity scene or .prefab asset")
    output = Path(output).resolve()
    requested_source = Path(source).resolve()
    if output.is_relative_to(requested_source) or output.is_relative_to(project.root) or project.root.is_relative_to(output):
        raise ValueError("Output must be separate from source project")
    if output.exists():
        raise ValueError("Output directory already exists")
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent, prefix=".unity-import-") as tmp:
        candidate = Path(tmp) / "project"
        assets = candidate / "assets"
        assets.mkdir(parents=True)
        compiler = Compiler(project, path, assets)
        write_json(assets / "scene.azurelevel", compiler.level(path))
        scene_meta = path.with_suffix(path.suffix + ".meta")
        scene_key = project.relative(path)
        if scene_meta.is_file():
            metadata = GUID.search(project.read(scene_meta).decode("utf-8-sig"))
            if not metadata:
                raise ValueError("Scene metadata requires a Unity GUID")
            scene_key = metadata[1].lower()
        scene_id = str(uuid.uuid5(uuid.NAMESPACE_URL, "unity:scene:" + scene_key))
        write_json(candidate / "project.azureproject",
                   {"schemaVersion": 1, "id": scene_id, "name": path.stem, "mounts": [{"name": "assets", "path": "assets"}],
                    "startupScene": "assets:/scene.azurelevel"})
        report = {"schemaVersion": 1, "generatorVersion": 1, "scene": project.relative(path),
                  "dependencies": dict(sorted(project.dependencies.items())), "bindings": compiler.bindings,
                  "materials": compiler.materials, "environment": compiler.environment, "controllers": compiler.controllers,
                  "controllerCoverage": compiler.controller_coverage,
                  "lightmapScenarios": compiler.lightmap_scenarios,
                  "externalPrefabs": compiler.external_prefabs,
                  "diagnostics": project.warnings, "outputs": {p.relative_to(candidate).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
                                                               for p in sorted(candidate.rglob("*")) if p.is_file()}}
        if material_profiles is not None:
            report["materialProfiles"] = {"sha256": profile_hash}
        if strict and project.warnings:
            raise ValueError("Strict import rejected diagnostics: " + json.dumps(project.warnings, ensure_ascii=False))
        write_json(candidate / "unity-import.json", report)
        # Windows indexers may briefly hold the files just closed by this process.
        for delay in (0., .02, .08, .25, .5):
            if delay:
                time.sleep(delay)
            try:
                candidate.rename(output)
                break
            except PermissionError as error:
                if output.exists() or getattr(error, "winerror", None) not in (5, 32) or delay == .5:
                    raise
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("scene", help="Assets-relative project path, including Assets/")
    parser.add_argument("output", type=Path)
    parser.add_argument("--strict", action="store_true")
    parser.add_argument("--material-profiles", type=Path, help="Explicit shader and material profile manifest")
    parser.add_argument("--max-asset-mib", type=int, default=DEFAULT_ASSET_BYTES // 1048576)
    args = parser.parse_args()
    try:
        result = compile_project(args.project, args.scene, args.output, args.strict, args.max_asset_mib * 1048576,
                                 material_profiles=args.material_profiles)
    except (ValueError, KeyError, IndexError, TypeError, OSError) as error:
        parser.exit(1, f"Unity import failed: {error}\n")
    print(f"{len(result['bindings'])} mesh bindings, {len(result['diagnostics'])} diagnostics: {args.output}")
