"""Stage the verified night material and lighting recipe on a banded Room project."""

import argparse
from io import BytesIO
import json
from pathlib import Path
import uuid

from PIL import Image

from tools.npr_room.room_night import BOUNCE, PAPER_LIGHT, SCREEN, digest
from tools.npr_room.room_relight import BODY, FACE, HAIR, OUTFIT, apply, encode, material_path


SOFTBOOKS = "2c9b6a68-d8a8-53c6-8b3b-53d8251f07d3"
PLANT = "f5d16c1e-ee34-5ffc-8436-4dea7bbabe75"
COFFEE = "7658b798-473f-5962-9cc2-ee542f584d3f"
SHELF = "captured-surfaces-night/2312e37cb4835433abb193dea8ada294.azurematerial"
LAMP = "source-fixtures/301dc59484ab5f44a340116f9b01486d.gltf"


def linear_color(rgb):
    """Decode normalized sRGB light colors for a linear scene."""
    if len(rgb) != 3 or any(type(c) not in (int, float) or not 0 <= c <= 1 for c in rgb):
        raise ValueError("Expected three sRGB channels")
    return [c/12.92 if c <= .04045 else ((c+.055)/1.055)**2.4 for c in rgb]


def soft_band(border, width, low, high):
    """Bake one bounded smooth transition into a linear RGB response table."""
    if (not 0 < width <= 1 or not width/2 <= border <= 1-width/2
            or len(low) != 3 or len(high) != 3
            or any(type(c) is not int or not 0 <= c <= 255 for c in (*low, *high))):
        raise ValueError("Invalid angular band")

    def pixel(i):
        t = min(1., max(0., (i/255-border)/width+.5))
        t = t*t*(3-2*t)
        return tuple(round(x+t*(y-x)) for x, y in zip(low, high)) + (255,)

    row = Image.new("RGBA", (256, 1))
    row.putdata([pixel(i) for i in range(256)])
    output = BytesIO()
    row.save(output, format="PNG")
    return output.getvalue()


def lamp_fill(scene):
    """Use the mounted source position and the existing night activation group."""
    def unique(rows, key):
        value, = (v for v in rows if v["id"] == key)
        return value

    source = unique(scene["lights"], PAPER_LIGHT)
    fill = unique(scene["lights"], BOUNCE)
    if (source["shape"]["type"] != "spot" or fill["shape"]["type"] != "point"
            or source["enabled"] or fill["enabled"] or source["nodeId"] == fill["nodeId"]):
        raise ValueError("Unexpected night lamp setup")

    def transform(light):
        return unique(scene["nodes"], light["nodeId"])["components"]["azure.transform"]["data"]

    transform(fill)["translation"] = list(transform(source)["translation"])
    fill.update(radius=1, intensity=.24, color=linear_color([.8627451, .7581753, .3490196]))
    fill["shape"].update(falloff="inverse-square", specularScale=0.)


def surface(doc):
    material, = doc["surface"]["materials"]
    return material


def verify_inputs(root, files):
    for name, expected in files.items():
        path = root/name
        if path.is_symlink() or not path.resolve().is_relative_to(root):
            raise ValueError(f"Unowned input: {name}")
        current = digest(path.read_bytes()) if path.exists() else None
        if current not in (expected["before"], expected["after"]):
            raise ValueError(f"Unrecognized staged asset: {name}")


def plan(assets):
    root = assets.resolve(strict=True)
    lock = json.loads(Path(__file__).with_name("room-night-style.json").read_bytes())
    if lock["schemaVersion"] != 1:
        raise ValueError("Unknown night material recipe")
    files = lock["files"]
    verify_inputs(root, files)
    changes = {}

    def read(path):
        if path.is_symlink() or not path.resolve().is_relative_to(root):
            raise ValueError(f"Unowned input: {path}")
        return path.read_bytes() if path.exists() else None

    def put(path, data, *, generated=False):
        prior = read(path)
        name = path.relative_to(root).as_posix()
        if name not in files or digest(data) != files[name]["after"]:
            raise ValueError(f"Unverified night output: {name}")
        if prior == data:
            return
        if generated != (prior is None):
            raise ValueError(f"Unexpected or missing asset: {path}")
        changes[path] = prior, data

    def write_material(path, doc):
        meta = Path(str(path)+".azmeta")
        record = json.loads(read(meta))
        if uuid.UUID(record["id"]).hex != path.stem:
            raise ValueError(f"Wrong material identity: {path}")
        record["dependencies"] = sorted(slot["asset"] for slot in doc["textures"].values())
        put(path, encode(doc))
        put(meta, encode(record))

    for identity in (FACE, BODY, OUTFIT, HAIR):
        path = material_path(root, identity)
        doc = json.loads(read(path))
        m = surface(doc)
        profile = m["extras"]["azureRenderMaterial"]
        base = m["pbrMetallicRoughness"]
        adjustment = profile["colorAdjustment"]
        if identity == HAIR:
            if profile["class"] != "generic" or "nprDiffuse" not in profile:
                raise ValueError("Unexpected hair lighting model")
            profile["specularInput"] = dict(schemaVersion=1, source="emissive-alpha", scale=.08)
            base["baseColorFactor"] = [.64, .81, 1, 1]
            adjustment["tint"] = [.043, .115, .27, .22]
            put(path, encode(doc))
            continue
        skin = identity != OUTFIT
        border = .56 if skin else .60
        key = str(uuid.uuid5(uuid.NAMESPACE_URL, f"azure:toon-penumbra-v1:{border}"))
        slot = doc["textures"]["1"]
        original = str(uuid.uuid5(uuid.NAMESPACE_URL, f"azure:angular-band:{border}"))
        if (profile["class"] != ("skin" if skin else "fabric") or slot["usage"] != "linear"
                or slot["asset"] not in (original, key) or profile["diffuseRamp"]["texture"] != 1
                or "nprDiffuse" in profile):
            raise ValueError("Expected a staged per-light band material")
        if skin:
            base["baseColorFactor"] = [1, .88, 1, 1]
            adjustment.update(contrast=1.095, brightness=1.23, tint=[.22, .17, .44, .072])
            pixels = soft_band(border, .024, [1, 2, 4], [210]*3)
        else:
            base["baseColorFactor"] = [1, .90, 1, 1]
            pixels = soft_band(border, .024, [6]*3, [225]*3)
        png = material_path(root, key).with_suffix(".png")
        put(png, pixels, generated=True)
        put(Path(str(png)+".azmeta"), encode(dict(id=key, schemaVersion=1, dependencies=[],
            settings=dict(retainSourceSnapshot=False))), generated=True)
        slot["asset"] = key
        write_material(path, doc)

    # The captured shelf and planter share mt_desktop and its atlas. The soft
    # books provide the matching shadow color, blur and threshold contract.
    for key in (SOFTBOOKS, COFFEE):
        path = material_path(root, key)
        doc = json.loads(read(path))
        m = surface(doc)
        m["pbrMetallicRoughness"]["baseColorFactor"] = [.93207544, .92679954, .92679954, 1]
        m["extras"]["azureRenderMaterial"]["nprDiffuse"]["sceneBands"]["maximum"] = 1
        put(path, encode(doc))
        if key == SOFTBOOKS:
            template = doc

    atlas = "03f21df3-528d-ff74-5b42-54bfc9558859"
    surface(template)["name"] = "mt_desktop"
    template["textures"]["0"] = dict(asset=atlas, usage="albedo")
    for path in (root/SHELF, material_path(root, PLANT)):
        source = json.loads(read(path))
        if source["textures"].get("albedo", source["textures"].get("0")) != template["textures"]["0"]:
            raise ValueError(f"Unexpected desktop atlas: {path}")
        write_material(path, template)

    level = root/"room.azurelevel"
    scene = json.loads(read(level))
    lamp_fill(scene)
    put(level, encode(scene))
    for file, strength in ((SCREEN, 5.8), (LAMP, 1.6)):
        path = root/file
        doc = json.loads(read(path))
        m, = doc.get("surface", doc)["materials"]
        if m["emissiveTexture"]["index"] != (1 if file == LAMP else 0):
            raise ValueError("Unexpected fixture emission map")
        m.setdefault("extensions", {})["KHR_materials_emissive_strength"] = {"emissiveStrength": strength}
        if file == LAMP:
            used = doc.setdefault("extensionsUsed", [])
            if "KHR_materials_emissive_strength" not in used:
                used.append("KHR_materials_emissive_strength")
            m["pbrMetallicRoughness"].update(roughnessFactor=.68, metallicFactor=0)
        put(path, encode(doc))
    return changes


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", type=Path, required=True)
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    changes = plan(args.assets)
    if args.apply:
        apply(changes)
    print(json.dumps({str(p): dict(before=digest(a), after=digest(b))
                      for p, (a, b) in changes.items()}, indent=2))
