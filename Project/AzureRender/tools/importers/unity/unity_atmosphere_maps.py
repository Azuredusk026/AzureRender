"""Publish one verified set of desktop atmosphere maps for a resident Unity level."""
from copy import deepcopy
from hashlib import sha256
from io import BytesIO
import re

from PIL import Image

from unity_sky_program import SkyPrograms
from unity_sky_projection import read_dome
from unity_shaderlab import saved_properties, texture_encoding, texture_settings
from unity_source import external, local


# The runtime scripts bind sky and cloud maps on the sphere. The fog shader
# additionally samples a local material texture with its own importer settings.
_PREFIX = r"(?:RecoveryFallback/)?Distant Lands/Cozy/(?:URP/)?Stylized "
_LAYERS = {
    "skyMesh": (re.compile(_PREFIX + r"Sky Desktop"),
                {"starMap": "_StarMap", "galaxyMap": "_GalaxyMap", "galaxyStarMap": "_GalaxyStarMap",
                 "galaxyVariationMap": "_GalaxyVariationMap", "lightScatteringMap": "_LightScatteringMap"}),
    "cloudMesh": (re.compile(_PREFIX + r"Clouds \(COZY Desktop\)"),
                  {"cloudTexture": "_CloudTexture", "cirrusCloudTexture": "_CirrusTexture",
                   "altocumulusCloudTexture": "_AltocumulusTexture", "cirrostratusCloudTexture": "_CirrostratusTexture",
                   "chemtrailsTexture": "_ChemtrailsTexture"}),
    "fogMesh": (re.compile(_PREFIX + r"Fog \(Desktop\)"), {"fogVariationTexture": "_FogVariationTexture"}),
}


def _bindings(compiler, sphere, profile):
    project = compiler.project
    result, layers = {}, {}
    for name, (pattern, slots) in _LAYERS.items():
        renderer = compiler.docs.get(local(sphere.get(name)))
        if not renderer or renderer.kind not in ("MeshRenderer", "SkinnedMeshRenderer"):
            continue
        for ref in renderer.data.get("m_Materials", []):
            if local(ref) == "0":
                continue
            obj = external(project, ref, "Material") if ref.get("guid") else compiler.docs.get(local(ref))
            if not obj or obj.kind != "Material":
                raise ValueError("Missing atmosphere material on " + name)
            # Atmosphere controls come from the sphere. The cloud cutout
            # threshold is local to the shell material.
            groups = ("m_TexEnvs", "m_Floats", "m_Ints") if name == "cloudMesh" else ("m_TexEnvs",)
            saved = saved_properties(project, obj, pattern, groups=groups)
            if not saved:
                continue
            if name in layers:
                raise ValueError("Ambiguous atmosphere material on " + name)
            shader, properties = saved
            layers[name] = {"renderer": renderer.source_id, "material": project.relative(obj.path),
                            "fileID": obj.source_id, "shader": shader}
            if name in ("skyMesh", "cloudMesh"):
                dome = read_dome(compiler, renderer)
                if dome:
                    layers[name]["dome"] = dome
            if name == "cloudMesh" and "_ClippingThreshold" in properties:
                layers[name]["cutoff"] = float(properties["_ClippingThreshold"][1])
            elif name == "cloudMesh" and "_AlphaCutoff" in properties:
                enabled = float(properties.get("_AlphaCutoffEnable", (None, 1))[1])
                if enabled not in (0, 1):
                    raise ValueError("Invalid cloud alpha cutoff switch")
                if enabled:
                    layers[name]["cutoff"] = float(properties["_AlphaCutoff"][1])
            for key, prop in slots.items():
                if key in profile:
                    texture, origin = profile[key], "profile"
                elif key in sphere:
                    texture, origin = sphere[key], "scene"
                elif prop in properties and properties[prop][0] == "textures":
                    texture, origin = properties[prop][1].get("m_Texture"), "material"
                else:
                    continue
                if local(texture) != "0":
                    result[key] = (texture, origin)
    return layers, result


def _publish(compiler, ref):
    from unity_material import image_bytes, texture_source
    project = compiler.project
    path = project.resolve(ref)
    raw = texture_source(project, ref)
    metadata = texture_settings(project, path)
    encoding = texture_encoding(project, path, metadata) or "srgb"
    with Image.open(BytesIO(raw)) as image:
        width, height = image.size
        if image.format == "PNG":
            image.verify()
        else:
            raw = image_bytes(image.convert("RGBA"))
    limit = int(metadata.get("maxTextureSize", max(width, height)))
    for target in metadata.get("platformSettings", []) or []:
        if target.get("buildTarget") == "Standalone" and int(target.get("overridden", 0)):
            limit = int(target["maxTextureSize"])
    if limit <= 0:
        raise ValueError("Invalid sky image dimension limit")
    digest = sha256(raw).hexdigest()
    output = compiler.output / f"sky-{digest}.png"
    if output.is_symlink() or (output.exists() and output.read_bytes() != raw):
        raise ValueError("Conflicting sky image at " + output.name)
    if not output.exists():
        with output.open("xb") as stream:
            stream.write(raw)
    return {"guid": ref["guid"].lower(), "fileID": local(ref), "source": project.relative(path),
            "dimensions": [width, height], "limit": min(limit, max(width, height)), "sha256": digest,
            "asset": "assets:/" + output.name, "srgb": encoding == "srgb"}


class AtmosphereMaps:
    """Lighting presets share a level descriptor. Only parameters change with the preset."""
    def __init__(self, compiler):
        self.compiler = compiler
        bindings = getattr(compiler, "runtime_config", {}).get("sourceLighting", {})
        self.programs = SkyPrograms(compiler.project, bindings.get("shaderBundle"))
        self.identities = None
        self.images = {}
        self.settings = None

    def resolve(self, sphere, profile):
        layers, slots = _bindings(self.compiler, sphere, profile)
        ids = {k: (v["guid"].lower(), local(v)) for k, (v, _) in slots.items()}
        if self.identities is not None and self.identities != ids:
            raise ValueError("Resident lighting presets require the same sky image set")
        self.identities = ids
        if not slots:
            return {}
        if "skyMesh" in layers:
            layer = layers["skyMesh"]
            program = self.programs.resolve(layer["shader"]["name"])
            if program:
                layer["program"] = program
        records, maps = {}, {}
        for key, identity in ids.items():
            reference, origin = slots[key]
            if identity not in self.images:
                self.images[identity] = _publish(self.compiler, reference)
            source = self.images[identity]
            records[key] = dict(source, origin=origin)
            maps[key] = {k: source[k] for k in ("asset", "srgb")}
        largest = max(v["limit"] for v in records.values())
        self.settings = {"schemaVersion": 1, "maps": maps, "maxDimension": min(8192, max(64, largest))}
        return {"skyLayers": layers, "skyImages": records}

    def apply(self, settings, previous=None):
        current = settings.get("skyMaterial")
        if current == self.settings:
            return
        if current is not None and current != previous:
            if previous is not None or self.settings is not None:
                raise ValueError("Conflicting authored skyMaterial")
            return
        if self.settings:
            settings["skyMaterial"] = deepcopy(self.settings)
        else:
            settings.pop("skyMaterial", None)
