"""Compile a Unity text scene into a relocatable AzureRender project."""
import argparse
import base64
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor
import hashlib
import io
import json
import math
from pathlib import Path
import tempfile
import time
import uuid

import numpy as np
from PIL import Image

from unity_material import image_bytes, material_slot, sidecar, texture_source
from unity_material_tracks import bind_tracks
from unity_mesh import Model, euler, mesh, position, rotation, vector
from unity_source import DEFAULT_ASSET_BYTES, GUID, Project, component, expand, external, local, write_json
from unity_environment import environment, transform_matrix
from unity_source import Object
from unity_prefabs import PrefabLibrary
from unity_outfits import publish_outfits
from unity_music import mount_music
from unity_timers import mount_chimes
from unity_mixer import mount_mixer
from unity_project import presentation_options, publish_settings
from unity_scenarios import Scenarios
from unity_variants import (discover as discover_variants, manifest as variant_manifest,
                            apply_decoration_defaults, apply_decoration_state,
                            apply_decoration_gltf_visibility, decoration_manifest,
                            discover_decoration_slots)
from unity_ui import compile_canvases, is_canvas_transform
from unity_ui_sprites import crop_sprite, render_patches
from unity_ui_actions import bind_actions, mount_canvas
from unity_ui_lighting import publish_lighting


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
    def __init__(self, project, path, output, prefabs=None, prefix=""):
        self.project, self.output = project, output
        self.prefabs = prefabs or PrefabLibrary()
        self.docs = expand(project, path, prefix)
        self.source_ids = {obj.source_id: key for key, obj in self.docs.items() if obj.path == path}
        self.components, self.children = defaultdict(dict), defaultdict(list)
        self.objects, self.transforms, self.owners = {}, {}, {}
        self.nodes, self.resources, self.lights = [], [], []
        self.materials, self.bindings, self.environment, self.controllers = [], [], [], []
        self.controller_coverage = []
        self.humanoid = []
        self.avatar_groups = {}
        self.lightmaps = {}
        self.lightmap_scenarios = []
        self.scenarios = Scenarios()
        self.external_prefabs = []
        self.batches = {}
        self.volume_colliders = set()
        self.settings = {"sceneLighting": True, "platform": False, "stylized": False}
        self.variant_sets = []
        self.decoration_slots = []
        self.environment_meshes = set()
        self.sky_shell_materials = set()
        self.environment_shell_meshes = set()
        self.ui_documents = []
        self.ui_sprite_cache = {}
        self._ui_atlas = None
        self.ui_mount = None
        self.runtime_config = getattr(project, "runtime_config", {})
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

    def ui_sprite(self, reference):
        """Publish a Sprite crop beside its RML document.

        Unity Canvas documents refer to Sprite sub-assets. RmlUi receives a
        normal relative file path, so the importer resolves the Sprite's
        source texture and writes a deterministic PNG crop. A failed crop is
        reported as a diagnostic. The original GUID remains in the manifest.
        """
        if not isinstance(reference, dict) or local(reference) == "0":
            return None
        patch = reference.get("_uiPatch")
        key = (str(reference.get("guid", "")).lower(), local(reference), patch)
        if key in self.ui_sprite_cache:
            return self.ui_sprite_cache[key]
        try:
            sprite = external(self.project, reference, "Sprite")
            texture = sprite.data.get("m_RD", {}).get("texture", {})
            if not isinstance(texture, dict) or local(texture) == "0":
                raise ValueError("Sprite has no source texture")
            # Many UI sprites share a large atlas. Bound the decoded cache
            # to one texture for the lifetime of this compilation.
            texture_key = (texture.get("guid"), local(texture))
            atlas = getattr(self, "_ui_atlas", None)
            if atlas is None or atlas[0] != texture_key:
                raw = texture_source(self.project, texture)
                with Image.open(io.BytesIO(raw)) as image:
                    self._ui_atlas = atlas = (texture_key, image.convert("RGBA"))
            image = crop_sprite(atlas[1], sprite.data)
            if patch:
                image = render_patches(image, sprite.data, patch)
            payload = image_bytes(image)
            digest = hashlib.sha256(payload).hexdigest()[:20]
            filename = f"ui-sprite-{digest}.png"
            path = self.output / filename
            if not path.is_file():
                path.write_bytes(payload)
            self.ui_sprite_cache[key] = filename
            return filename
        except (OSError, TypeError, ValueError, KeyError, IndexError, OverflowError) as error:
            self.project.warning(self.docs.get(key[1], next(iter(self.docs.values()))),
                                 "m_Sprite", "ui-sprite-export-failed:" + str(error))
            self.ui_sprite_cache[key] = None
            return None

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
        if "m_Mesh" not in obj.data or local(obj.data["m_Mesh"]) == "0":
            self.project.warning(obj, "m_Mesh", "unassigned-mesh")
            return
        from unity_animation import animator_for, bind
        from unity_humanoid import has_human
        parent, animator = animator_for(self, key)
        if (animator and local(animator.data.get("m_Avatar")) != "0"
                and local(animator.data.get("m_Controller")) != "0" and has_human(self, animator)):
            group = self.avatar_groups.setdefault(parent, (animator, []))[1]
            group.append((key, obj, renderer, active and renderer.data.get("m_Enabled", "1") != "0"))
            return
        model = Model()
        mesh_obj, shapes, overrides, binding = self.geometry(model, key, obj, renderer)
        from unity_material import bake_surface_uvs, lightmap
        if self.scenarios.prepare_uvs(renderer, model):
            bake_surface_uvs(model)
            baked = None
        else:
            baked = lightmap(self, model, renderer)
        root, component_data = bind(self, key, model, renderer, mesh_obj, shapes)
        visible = (active and renderer.data.get("m_Enabled", "1") != "0"
                   and key not in self.environment_shell_meshes)
        self.publish_model(key, model, root, mesh_obj.data.get("m_Name", "mesh-"+key), overrides, visible,
                           component_data, [binding], renderer)
        if baked:
            self.environment.append({"node": "mesh-"+key, "lightmap": baked})

    def geometry(self, model, key, obj, renderer):
        sources = self.project
        ref = self.resource_ref(obj.data["m_Mesh"])
        if ref.get("guid") == "0000000000000000e000000000000000":
            mesh_obj = Object("BuiltinMesh", {"m_Name": "Primitive " + local(ref)}, obj.path, local(ref))
        else:
            mesh_obj = external(sources, ref, "Mesh")
        slot_base = getattr(model, "source_slots", 0)
        model.source_slots = slot_base + len(renderer.data.get("m_Materials", []))
        slots = [material_slot(self, model, self.resource_ref(ref), slot_base+slot,
                               environment=key in self.environment_meshes)
                 for slot, ref in enumerate(renderer.data.get("m_Materials", []))]
        if any(binding is not None and binding[1] in self.sky_shell_materials for _, binding in slots):
            self.environment_shell_meshes.add(key)
        owner = self.objects.get(local(self.transforms[key].data.get("m_GameObject", {})))
        semantic_name = str(owner.data.get("m_Name", "") if owner else "").casefold()
        authored = self.runtime_config.get("refreshBoundMaterials") and "materialProfiles" not in self.runtime_config
        if not authored and ("window" in semantic_name or "glass" in semantic_name):
            # Unity projects often keep window panes in an opaque custom
            # shader. Preserve the authored geometry but lower the pane alpha
            # so the imported sky and exterior remain visible.
            for material_index, _ in slots:
                if material_index is None or material_index >= len(model.data.get("materials", [])):
                    continue
                material = model.data["materials"][material_index]
                if material.get("alphaMode") == "OPAQUE":
                    material["alphaMode"] = "BLEND"
                    material["doubleSided"] = True
                    material.setdefault("pbrMetallicRoughness", {}).setdefault("baseColorFactor", [1, 1, 1, 1])[3] = .18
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
        # An avatar can combine renderers sharing a material but with distinct
        # casting policies. Keep the choice on each emitted draw, including LODs.
        if int(renderer.data.get("m_CastShadows", 1)) == 0:
            for primitive in model.data["meshes"][-1]["primitives"]:
                primitive.setdefault("extras", {})["azureCastShadows"] = False
        binding = {"source": sources.relative(mesh_obj.path), "fileID": mesh_obj.source_id,
                   "materialSlots": len(materials), "morphs": shape_names, "skin": bool(renderer.data.get("m_Bones")),
                   "transform": key}
        if batch:
            binding["staticBatch"] = {"first": batch[0], "count": count}
        if mesh_obj.kind == "BuiltinMesh":
            binding["builtin"] = ref["guid"]
        return mesh_obj, shape_names, overrides, binding

    def render_avatars(self):
        from unity_animation import bind_avatar
        from unity_material import bake_surface_uvs
        for parent, (animator, group) in self.avatar_groups.items():
            model, overrides, bindings, renderers = Model(), {}, [], []
            for key, obj, renderer, visible in group:
                mesh_obj, shapes, slots, binding = self.geometry(model, key, obj, renderer)
                overrides.update(slots)
                renderers.append((key, renderer, mesh_obj, shapes, visible))
                binding.update(renderer=key, visible=visible)
                bindings.append(binding)
            bake_surface_uvs(model)
            component_data, nodes = bind_avatar(self, parent, animator, model, renderers)
            for binding, index in zip(bindings, nodes):
                binding["meshNode"] = index
            self.publish_model(parent, model, parent, model.data["nodes"][0]["name"], overrides,
                               any(r[-1] for r in renderers), component_data, bindings)

    def publish_model(self, key, model, root, name, overrides, visible, animator, bindings, renderer=None):
        filename = f"mesh-{key}.gltf"
        if len(model.buffer) > 8*1024*1024 or id(renderer) in self.scenarios.renderers:
            # Reuse the published material images in large rigs and in every
            # scenario. Material compilation itself keeps a self-contained model.
            for image in model.data.get("images", []):
                mime, separator, encoded = image["uri"].partition(";base64,")
                if not separator:
                    continue
                fingerprint = hashlib.sha256(base64.b64decode(encoded, validate=True)).hexdigest()
                extension = ".jpg" if mime == "data:image/jpeg" else ".png"
                asset = self.output/("image-"+fingerprint[:20]+extension)
                if asset.is_file():
                    image["uri"] = asset.name
            binary = self.output / f"mesh-{key}.bin"
            binary.write_bytes(model.buffer)
            data = model.data
            data["buffers"] = [{"uri": binary.name, "byteLength": len(model.buffer)}]
        else:
            data = model.finish()
        if not self.scenarios.publish(self, key, renderer, model):
            write_json(self.output / filename, data)
        resource = f"mesh-{key}"
        self.resources.append({"id": resource, "asset": "assets:/" + filename})
        components = {"azure.renderable": component("azure.renderable", {"visible": visible})}
        if animator:
            components["azure.animator"] = animator
        self.nodes.append({"id": resource, "parentId": "node-" + root, "name": name,
                           "resourceId": resource, "materialSlots": overrides, "components": components})
        for binding in bindings:
            binding.update(node=resource, mesh=filename, clips=len(data.get("animations", [])))
            self.bindings.append(binding)

    def level(self, scene):
        order, active = self.hierarchy()
        self.variant_sets = discover_variants(self.docs, self.transforms, self.objects,
                                              self.children, active)
        self.decoration_slots = discover_decoration_slots(self.docs, self.transforms, self.objects,
                                                          self.children, active)
        apply_decoration_defaults(self.decoration_slots, self.runtime_config)
        self.environment_meshes = {
            transform
            for variant_set in self.variant_sets
            for variant in variant_set["variants"].values()
            for transform in [variant["root"], *variant["descendants"]]
        }
        supported = {"GameObject", "Transform", "RectTransform", "Camera", "Light", "MeshFilter", "MeshRenderer",
                     "SkinnedMeshRenderer", "Animator", "SceneRoots", "RenderSettings",
                     "Mesh", "Material", "Texture2D", "AnimationClip", "AnimatorController", "AvatarMask"}
        env = {"LightmapSettings", "LightingSettings", "LightingDataAsset", "ReflectionProbe", "LightProbeGroup", "LightProbes"}
        bindings = environment(self, active)
        canvas_owners = {local(obj.data.get("m_GameObject", {})) for obj in self.docs.values()
                         if obj.kind == "Canvas"}
        options = self.presentation = presentation_options(self.project, self.runtime_config, self.output)
        self.ui_documents = compile_canvases(
            self.docs, self.output, self.ui_sprite, self.runtime_config.get("uiHiddenNameContains", ()), options)
        if self.ui_documents:
            # Select the largest authored Canvas as the generic primary HUD.
            # The rule is independent of project-specific object names.
            self.ui_mount = dict(max(
                self.ui_documents,
                key=lambda row: (int(row.get("controlCount", 0)), str(row.get("id", "")))),
                role="primary", enabled=True)
        self.external_prefabs = self.prefabs.collect(self)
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
                if not is_canvas_transform(obj, canvas_owners, self.docs):
                    self.project.warning(obj, "m_AnchorMin", "canvas-layout-requires-UI-adapter")
            elif obj.kind in env or (obj.kind == "MonoBehaviour" and ("sharedProfile" in obj.data or "m_SharedProfile" in obj.data)):
                continue
            elif (obj.kind not in supported
                  and not (obj.kind == "MonoBehaviour" and
                           ("blendableLightmaps" in obj.data or "m_BlendableLightmaps" in obj.data
                            or "lightingScenario" in obj.data or "sceneLightmapDatas" in obj.data
                            or "sceneLightmapScenarios" in obj.data))
                  and id(obj) not in self.volume_colliders and id(obj) not in self.scenarios.handled):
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
            if self.ui_mount and local(tr["m_GameObject"]) == str(self.ui_mount["id"]):
                mount_canvas(node, self.ui_mount)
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
        self.render_avatars()
        mount_music(self.nodes, options)
        mount_chimes(self.nodes, options)
        mount_mixer(self.nodes, options)
        apply_decoration_state(self.nodes, self.decoration_slots, self.bindings)
        apply_decoration_gltf_visibility(self.output, self.decoration_slots,
                                         self.bindings, self.nodes)
        return {"schemaVersion": 1, "id": scene.stem, "sceneType": "sample", "resources": self.resources,
                "renderSettings": self.settings, "nodes": self.nodes, "lights": self.lights,
                "externalPrefabs": self.external_prefabs,
                "variantSets": variant_manifest(self.variant_sets),
                "decorationSlots": decoration_manifest(self.decoration_slots),
                "uiDocuments": self.ui_documents,
                "uiMounts": [self.ui_mount] if self.ui_mount else [], **bindings}


def register_outputs(candidate, scene_id, workers):
    """Register every generated asset before Player scans it. Keep source UUIDs intact."""
    assets = candidate / "assets"
    namespace = uuid.UUID(scene_id)
    # A previously launched package may contain mutable driver caches, locks
    # and asset indexes. They are owned by the Player and may change on exit.
    cache = candidate / ".azure" / "cache"
    paths = {p for p in candidate.rglob("*") if not p.is_relative_to(cache) and p.is_file()}

    def register(path):
        metadata = path.with_suffix(path.suffix + ".azmeta")
        if path.is_relative_to(assets) and path.suffix != ".azmeta" and metadata not in paths:
            sidecar(path, str(uuid.uuid5(namespace, path.relative_to(assets).as_posix())))
            return metadata

    def digest(path):
        checksum = hashlib.sha256()
        with path.open("rb") as stream:
            for block in iter(lambda: stream.read(1024*1024), b""):
                checksum.update(block)
        return path.relative_to(candidate).as_posix(), checksum.hexdigest()

    # Only disjoint assets run concurrently. Join registration before hashing,
    # and preserve the exact same output ordering at every worker count.
    # Registration is dominated by small sidecar writes and bounded hashing.
    # Keep clip_workers as the caller-facing CPU limit while allowing the
    # independent filesystem tasks to overlap on the managed export volume.
    register_workers = min(32, max(1, workers * 4))
    with ThreadPoolExecutor(max_workers=register_workers) as pool:
        added = list(pool.map(register, sorted(paths)))
        paths.update(p for p in added if p is not None)
        return dict(pool.map(digest, sorted(paths)))


def _load_runtime_config(path, max_asset_bytes):
    if path is None:
        return {}, None, None
    path = Path(path).resolve(strict=True)
    if not path.is_file() or path.stat().st_size > max_asset_bytes:
        raise ValueError("Expected a bounded runtime adapter manifest")
    raw = path.read_bytes()
    digest = hashlib.sha256(raw).hexdigest()
    value = json.loads(raw.decode("utf-8-sig"))
    if not isinstance(value, dict) or value.get("schemaVersion") != 1:
        raise ValueError("Expected runtime adapter schemaVersion 1")
    if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
        raise ValueError("The runtime adapter manifest changed while loading")
    if "sourceMaterials" in value and type(value["sourceMaterials"]) is not bool:
        raise ValueError("Expected a boolean Unity sourceMaterials policy")
    if value.get("sourceMaterials"):
        value.pop("materialProfiles", None)
    if "sourceLighting" in value:
        # Optional offline preview selectors carry no authority over live Unity inputs.
        value.pop("lightingScenarios", None)
        value.get("uiPresentation", {}).pop("residentLightReceivers", None)
    return value, digest, path.parent


def _publish_material_profile(assets, profile_path, profile_hash, profiles):
    """Publish the identity manifest beside compiled materials for relocation."""
    target = assets / "material-profiles" / profile_path.name
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(profile_path.read_bytes())
    return {"asset": "assets:/material-profiles/" + profile_path.name,
            "sha256": profile_hash, "ruleCount": len(profiles)}


def compile_project(source, scene, output, strict=False, max_asset_bytes=DEFAULT_ASSET_BYTES, *,
                    material_profiles=None, clip_workers=1, preserve_unity_properties=False,
                    runtime_config=None, progress=None):
    def notify(fraction, message):
        if progress is not None:
            progress(fraction, message)

    if not isinstance(clip_workers, int) or not 1 <= clip_workers <= 6:
        raise ValueError("Expected 1 to 6 clip workers")
    notify(.05, "正在建立 Unity 资产索引")
    project = Project(source, max_asset_bytes)
    project.clip_workers = clip_workers
    project.strict = strict
    project.preserve_unity_properties = bool(preserve_unity_properties)
    project.runtime_config, runtime_hash, runtime_config_dir = _load_runtime_config(runtime_config, max_asset_bytes)
    if project.runtime_config.get("sourceMaterials"):
        if material_profiles is not None:
            raise ValueError("Source materials cannot be combined with a material override profile")
        project.preserve_unity_properties = True
    if material_profiles is None and isinstance(project.runtime_config.get("materialProfiles"), str):
        material_profiles = runtime_config_dir / project.runtime_config["materialProfiles"]
    profile_descriptor = None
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
        if material_profiles is not None:
            profile_descriptor = _publish_material_profile(
                assets, profile_path, profile_hash, project.material_profiles)
        notify(.18, "展开场景与预制体 · " + project.relative(path))
        compiler = Compiler(project, path, assets)
        notify(.32, f"编译 {len(compiler.docs)} 个对象的模型、材质、动画与界面")
        level = compiler.level(path)
        notify(.68, "装配灯光、动画轨道和运行期适配器")
        from unity_source_scenarios import compile_lighting
        source_lighting = compile_lighting(compiler)
        runtime_adapters = {
            "schemaVersion": 1,
            "kind": "AzureRender.UnityRuntimeAdapters",
            "decorationSlots": decoration_manifest(compiler.decoration_slots),
            "decorationBindings": [binding for binding in compiler.bindings
                                   if "visible" in binding],
            "uiMounts": [compiler.ui_mount] if compiler.ui_mount else [],
            "scene": {"id": path.stem, "startup": path.stem},
            "lightingScenarios": [variant.get("name") for scenario in compiler.lightmap_scenarios
                                   for variant in scenario.get("variants", [])],
            "audio": {"source": "project-data.azluadata", "routePolicy": "role"},
        }
        if profile_descriptor is not None:
            runtime_adapters["materialProfiles"] = profile_descriptor
        level["runtimeAdapters"] = "assets:/runtime-adapters.azluadata"
        levels = compiler.scenarios.levels(compiler, level, normalize_sky_settings)
        if source_lighting:
            for _, _, document, _ in levels:
                source_lighting.apply(document, document["lightingScenario"]["preset"])
        documents = [item[2] for item in levels]
        tracks = bind_tracks(compiler, compiler.bindings, documents)
        if tracks:
            runtime_adapters["materialTracks"] = tracks
        outfits = publish_outfits(compiler, compiler.decoration_slots, compiler.bindings,
                                  documents, compiler.ui_mount)
        if outfits:
            runtime_adapters["outfits"] = outfits
        scene_meta = path.with_suffix(path.suffix + ".meta")
        scene_key = project.relative(path)
        if scene_meta.is_file():
            metadata = GUID.search(project.read(scene_meta).decode("utf-8-sig"))
            if not metadata:
                raise ValueError("Scene metadata requires a Unity GUID")
            scene_key = metadata[1].lower()
        scene_id = str(uuid.uuid5(uuid.NAMESPACE_URL, "unity:scene:" + scene_key))
        for uri, descriptor, document, render_environment in levels:
            config = {"schemaVersion": 1, "id": scene_id, "name": path.stem,
                      "mounts": [{"name": "assets", "path": "assets"}], "startupScene": uri}
            if getattr(compiler, "material_stencil", False):
                config["materialStencil"] = True
            if render_environment:
                config["renderEnvironment"] = render_environment
            bind_actions(config, compiler.ui_mount)
            write_json(candidate / descriptor, config)
        documents = {uri: doc for uri, _, doc, _ in levels}
        from unity_scenery import publish_scenery
        scenery = publish_scenery(compiler, compiler.bindings, compiler.presentation, runtime_config_dir,
                                  compiler.ui_mount)
        if scenery:
            from unity_emitters import bind_emitters
            from unity_source_windows import bind_source_surfaces
            bind_emitters(compiler, compiler.presentation, scenery)
            bind_source_surfaces(compiler, compiler.presentation, scenery, lighting=source_lighting,
                                 levels=documents.values())
            runtime_adapters["scenery"] = scenery
        resident = publish_lighting(candidate, compiler.lightmap_scenarios, documents,
                                    compiler.presentation, compiler.ui_mount)
        if resident:
            runtime_adapters["residentLighting"] = resident
        for uri, document in documents.items():
            write_json(assets / uri.removeprefix("assets:/"), document)
        from unity_entry import publish_entry
        launch = publish_entry(candidate, compiler, path, compiler.presentation, compiler.ui_mount)
        if launch:
            runtime_adapters["sceneFlow"] = launch
        write_json(assets / "runtime-adapters.azluadata", runtime_adapters)
        settings = publish_settings(candidate, project.runtime_config)
        notify(.86, "登记资产并计算输出摘要")
        outputs = register_outputs(candidate, scene_id, clip_workers)
        report = {"schemaVersion": 1, "generatorVersion": 2, "scene": project.relative(path),
                  "dependencies": dict(sorted(project.dependencies.items())), "bindings": compiler.bindings,
                  "materials": compiler.materials, "environment": compiler.environment, "controllers": compiler.controllers,
                  "controllerCoverage": compiler.controller_coverage,
                  "humanoid": compiler.humanoid,
                  "lightmapScenarios": compiler.lightmap_scenarios,
                  "externalPrefabs": compiler.external_prefabs,
                  "variantSets": variant_manifest(compiler.variant_sets),
                  "decorationSlots": decoration_manifest(compiler.decoration_slots),
                  "uiDocuments": compiler.ui_documents,
                  "uiMounts": [compiler.ui_mount] if compiler.ui_mount else [],
                  "runtimeAdapters": runtime_adapters,
                  "diagnostics": project.warnings, "outputs": outputs}
        if source_lighting:
            report["sourceLighting"] = source_lighting.audit
        if material_profiles is not None:
            report["materialProfiles"] = profile_descriptor
        if settings:
            report["projectSettings"] = settings
        if runtime_config is not None:
            report["runtimeConfig"] = {"sha256": runtime_hash}
        if progress is not None:
            for warning in project.warnings[:128]:
                notify(.94, json.dumps(warning, ensure_ascii=False))
        if strict and project.warnings:
            raise ValueError("Strict import rejected diagnostics: " + json.dumps(project.warnings, ensure_ascii=False))
        notify(.96, "写入工程清单")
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


def add_compile_arguments(parser):
    parser.add_argument("project", type=Path)
    parser.add_argument("scene", help="Assets-relative project path, including Assets/")
    parser.add_argument("output", type=Path)
    parser.add_argument("--strict", action="store_true")
    parser.add_argument("--clip-workers", type=int, choices=range(1, 7), default=1,
                        help="Bounded CPU processes for independent Avatar clips")
    parser.add_argument("--material-profiles", type=Path, help="Explicit shader and material profile manifest")
    parser.add_argument("--runtime-config", type=Path,
                        help="Declarative runtime adapter manifest for initial slots and mounts")
    parser.add_argument("--preserve-unity-properties", action="store_true",
                        help="Keep otherwise unmapped Unity material properties in a neutral extension")
    parser.add_argument("--max-asset-mib", type=int, default=DEFAULT_ASSET_BYTES // 1048576)


def compile_options(args, progress=None):
    return compile_project(args.project, args.scene, args.output, args.strict, args.max_asset_mib * 1048576,
                           material_profiles=args.material_profiles, clip_workers=args.clip_workers,
                           preserve_unity_properties=args.preserve_unity_properties,
                           runtime_config=args.runtime_config, progress=progress)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    add_compile_arguments(parser)
    args = parser.parse_args()
    try:
        result = compile_options(args)
    except (ValueError, KeyError, IndexError, TypeError, OSError) as error:
        parser.exit(1, f"Unity import failed: {error}\n")
    print(f"{len(result['bindings'])} mesh bindings, {len(result['diagnostics'])} diagnostics: {args.output}")
