"""Derive transport inputs from the verified local resampled atrium floor, without reference pixels."""

import argparse
import copy
import hashlib
import io
import json
from pathlib import Path

import numpy as np
from PIL import Image

from ..retarget_animation import qmatrix, read_glb
from .indirect_light_fixture import component, node

SOURCE = "50c29dae4a973518d091c014afe018d39a7d55691e78716309bf44c3e934fcb2"
FLOOR = ("cbd32c5f598fee78", "c45a236465439794", "91a2f67757e0b4ae")
TILE = 6
SAMPLES = 32


def require(valid, message):
    if not valid:
        raise ValueError(message)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def read(path):
    return json.loads(path.read_bytes())


def accessor(doc, binary, index):
    entry = doc["accessors"][index]
    view = doc["bufferViews"][entry["bufferView"]]
    kind = np.dtype({5126: "<f4", 5123: "<u2", 5125: "<u4"}[entry["componentType"]])
    width = {"SCALAR": 1, "VEC2": 2, "VEC3": 3}[entry["type"]]
    require("sparse" not in entry and not entry.get("normalized") and view["buffer"] == 0, "Unexpected accessor")
    stride = view.get("byteStride", kind.itemsize * width)
    offset = entry.get("byteOffset", 0)
    require(stride >= width * kind.itemsize and offset >= 0 and entry["count"] > 0 and
            offset + (entry["count"]-1) * stride + width * kind.itemsize <= view["byteLength"], "Accessor range")
    return np.ndarray((entry["count"], width), kind, binary, view.get("byteOffset", 0) + offset,
                      (stride, kind.itemsize))


def diffuse(color, orm, uv):
    # glTF slot 0 is sRGB. Slot 1 holds packed AO, roughness and metalness in linear space.
    def lookup(image):
        x, y = np.floor((uv % 1.) * (image.shape[1], image.shape[0])).astype(int).T
        return image[y % image.shape[0], x % image.shape[1], :3] / 255.

    rgb = lookup(color)
    linear = np.where(rgb <= .04045, rgb / 12.92, ((rgb + .055) / 1.055) ** 2.4)
    return linear * (1. - lookup(orm)[:, 2:3])


def images(root, entry, doc, binary, manifest):
    source = doc["materials"][0]
    binding = entry.get("materialSlots", {})
    if binding:
        folder = root / "floor-fixed"
        profile = folder / "floor-21.azurematerial"
        require(binding == {"name:" + source["name"]: read(profile.with_suffix(".azurematerial.azmeta"))["id"]},
                "Unknown material override")
        data = read(profile)
        require(data["typeId"] == "azure.profile" and not data["parameters"], "Unexpected profile")
        source = data["surface"]["materials"][0]
        manifest[profile.relative_to(root).as_posix()] = digest(profile)

        def load(index):
            path = folder / ("floor-21-" + ("base", "orm")[index] + ".png")
            sidecar = read(path.with_suffix(".png.azmeta"))
            require(not sidecar["settings"] and data["textures"][str(index)]["asset"] == sidecar["id"],
                    "Floor texture mismatch")
            manifest[path.relative_to(root).as_posix()] = digest(path)
            return path
    else:
        def load(index):
            view = doc["bufferViews"][doc["images"][doc["textures"][index]["source"]]["bufferView"]]
            start = view.get("byteOffset", 0)
            return io.BytesIO(binary[start:start + view["byteLength"]])

    pbr = source["pbrMetallicRoughness"]
    require(pbr.get("baseColorFactor", [1]*4) == [1]*4 and pbr.get("metallicFactor", 1) == 1,
            "Unexpected surface factors")
    result = []
    for key in ("baseColorTexture", "metallicRoughnessTexture"):
        require(set(pbr[key]) == {"index"}, "Unexpected texture transform")
        with Image.open(load(pbr[key]["index"])) as image:
            result.append(np.array(image.convert("RGB")))
    return result


def world_transform(scene, entry):
    nodes = {item["id"]: item for item in scene["nodes"]}
    result = np.eye(4)
    seen = set()
    while entry is not None:
        require(entry["id"] not in seen, "Cyclic world transform")
        seen.add(entry["id"])
        transform = entry["components"]["azure.transform"]["data"]
        radians = np.deg2rad(transform["rotation"]) * [-.5, .5, -.5]
        trs = np.eye(4)
        for axis, angle in enumerate(radians):
            trs[:3, :3] = trs[:3, :3] @ qmatrix([*(np.eye(3)[axis] * np.sin(angle)), np.cos(angle)])
        trs[:3, :3] *= transform["scale"]
        trs[:3, 3] = transform["translation"]
        result = trs @ result
        entry = nodes[entry["parentId"]] if entry["parentId"] else None
    return result


def mesh(root, scene, stem, manifest):
    path = root / "content-central" / ("mesh-" + stem + ".glb")
    manifest[path.relative_to(root).as_posix()] = digest(path)
    asset = read(path.with_suffix(".glb.azmeta"))["id"]
    resource, = [it["id"] for it in scene["resources"] if it["asset"] == asset]
    entry, = [it for it in scene["nodes"] if it.get("resourceId") == resource]
    transform = world_transform(scene, entry)
    require(entry["components"]["azure.renderable"]["data"]["visible"], "Hidden floor")
    doc, chunks = read_glb(path)
    require(len(chunks) == 2 and chunks[1][0] == 0x004E4942 and len(doc["nodes"]) == 1 and
            set(doc["nodes"][0]) == {"mesh", "name"} and len(doc["materials"]) == 1, "Unexpected GLB")
    primitive, = doc["meshes"][0]["primitives"]
    binary = chunks[1][1]
    indices = accessor(doc, binary, primitive["indices"]).reshape(-1, 3)
    xyz, normal, uv = [accessor(doc, binary, primitive["attributes"][key])
                       for key in ("POSITION", "NORMAL", "TEXCOORD_0")]
    require(np.allclose(transform[1, :3], [0, 1, 0]) and primitive.get("mode", 4) == 4,
            "Unexpected floor orientation")
    xyz = xyz @ transform[:3, :3].T + transform[:3, 3]
    height = next(n for n in scene["nodes"] if n["id"] == "hero")["components"]["azure.transform"]["data"]
    top = (np.abs(xyz[:, 1] - height["translation"][1]) < .006) & (normal[:, 1] > .999)
    surface = indices[top[indices].all(axis=1)]
    require(len(surface) > 0, "No support triangles")
    return xyz[surface], uv[surface], images(root, entry, doc, binary, manifest)


def rasterize(triangles, uv, textures, origin, step, canvas, heights):
    # Uniform world-area samples avoid overrepresenting dense bevels and tiny UV islands.
    for xyz, coords in zip(triangles, uv, strict=True):
        xz = (xyz[:, [0, 2]] - origin) / step - .5
        lo = np.maximum(np.ceil(xz.min(axis=0)).astype(int), 0)
        hi = np.minimum(np.floor(xz.max(axis=0)).astype(int) + 1, heights.shape)
        if np.any(hi <= lo):
            continue
        u, v = xz[1:] - xz[0]
        det = u[0]*v[1] - u[1]*v[0]
        if abs(det) < 1.e-9:
            continue
        x, z = np.mgrid[lo[0]:hi[0], lo[1]:hi[1]]
        dx, dz = x - xz[0, 0], z - xz[0, 1]
        a = (dx*v[1] - dz*v[0]) / det
        b = (dz*u[0] - dx*u[1]) / det
        inside = (a >= 0) & (b >= 0) & (a + b <= 1)
        weights = np.stack((1.-a[inside]-b[inside], a[inside], b[inside]), axis=-1)
        y = weights @ xyz[:, 1]
        keep = y > heights[x[inside], z[inside]]
        cell = x[inside][keep], z[inside][keep]
        heights[cell] = y[keep]
        canvas[cell] = diffuse(*textures, weights[keep] @ coords)


def derive(root):
    root = Path(root)
    src = root / "neutral/playable.azurelevel"
    require(digest(src) == SOURCE, "Use the verified A3 source scene")
    scene = read(src)
    inputs = {"neutral/playable.azurelevel": SOURCE}
    surfaces = [mesh(root, scene, stem, inputs) for stem in FLOOR]
    main = surfaces[-1][0].reshape(-1, 3)
    low, high = main.min(0), main.max(0)
    # Match the central strip's contiguous projection to the aperture.
    y = np.concatenate([s[0][:, :, 1].ravel() for s in surfaces])
    plane_y = .5 * (y.min() + y.max())
    origin = np.array([-12., -24.])
    heights = np.full((4 * SAMPLES, 8 * SAMPLES), -np.inf)
    colors = np.zeros((*heights.shape, 3))
    for surface in surfaces:
        rasterize(*surface, origin, TILE / SAMPLES, colors, heights)
    patches = []
    for i in range(4):
        for j in range(8):
            tile = np.s_[i*SAMPLES:(i+1)*SAMPLES, j*SAMPLES:(j+1)*SAMPLES]
            hit = np.isfinite(heights[tile])
            if not hit.any():
                continue
            # Equal-area square around the center of mass, clipped to the cell.
            width = TILE * float(np.sqrt(hit.mean()))
            local = (np.argwhere(hit).mean(0) + .5) / SAMPLES * TILE
            center = origin + TILE*np.array([i, j]) + np.clip(local, width/2, TILE-width/2)
            albedo = colors[tile][hit].mean(0)
            patch = component("azure.diffuse-reflector", dict(enabled=True, width=width, height=width,
                              albedo=albedo.tolist(), emission=[0., 0., 0.]))
            patches.append(node(f"transport-floor-{i}-{j}", (float(center[0]), float(heights[tile][hit].mean()),
                                float(center[1])), (90, 0, 0), components=[patch]))
    require(len(patches) >= 16, "Insufficient floor coverage")
    result = dict(inputs=inputs, surfaces=[len(item[0]) for item in surfaces], samples=int(np.isfinite(heights).sum()),
                  area=float(np.isfinite(heights).sum()) * (TILE/SAMPLES)**2,
                  meanAlbedo=colors[np.isfinite(heights)].mean(0).tolist(),
                  aperture=dict(center=[float((low[0]+high[0])/2), float(plane_y), float((low[2]+high[2])/2)],
                                width=float(high[0]-low[0]), height=float(high[2]-low[2]),
                                thickness=float(max(.006, y.max()-y.min()))), patches=patches)
    return scene, result


def apply(scene, profile, bounce=True, plane=True, scale=.375, intensity=1., max_distance=None,
          *, moving_sources=False, max_roughness=None, filter_radius=3.):
    result = copy.deepcopy(scene)
    nodes = result["nodes"]
    center = profile["aperture"]["center"]
    require(.125 <= scale <= 1 and 0 < intensity <= 16, "Invalid transport control")
    require(plane or not moving_sources, "Moving sources require a reflection plane")
    if bounce:
        grid = component("azure.indirect-light-grid", dict(enabled=True, sizeX=13, sizeY=5, sizeZ=19,
                         spacing=3., bounces=1, intensity=intensity, responseSeconds=.08))
        nodes.append(node("transport-grid", (-18., center[1] - 1.5, -27.), components=[grid]))
        nodes.extend(copy.deepcopy(profile["patches"]))
        hero, = [item["components"] for item in nodes if item["id"] == "hero"]
        capsule = hero["azure.character"]["data"]
        radius, half = capsule["radius"], capsule["halfHeight"]
        blocker = component("azure.indirect-light-blocker", dict(enabled=True,
                            radius=float((radius**3 + 1.5*half*radius**2)**(1/3)),
                            opacity=1., offset=[0., capsule["centerOffset"], 0.]))
        hero[blocker["type"]] = blocker
    if plane:
        ssr = result["renderSettings"]["screenSpaceReflection"]
        aperture = profile["aperture"]
        distance = max_distance if max_distance is not None else ssr["maxDistance"]
        require(.1 <= distance <= 1000, "Invalid reflection range")
        roughness = max_roughness if max_roughness is not None else ssr["maxRoughness"]
        require(.01 <= roughness <= 1 and 0 <= filter_radius <= 12, "Invalid reflection filter")
        mirror = component("azure.planar-reflector", dict(enabled=True, width=aperture["width"],
                           height=aperture["height"], resolutionScale=scale, clipBias=aperture["thickness"],
                           receiverThickness=aperture["thickness"], normalThreshold=.9,
                           maxRoughness=roughness, strength=ssr["strength"], filterRadius=filter_radius,
                           maxDistance=distance))
        if moving_sources:
            sources = [item["components"] for item in nodes if "azure.animator" in item["components"]]
            require(sources and all("azure.planar-source" not in item for item in sources),
                    "Expected unmarked animated sources")
            mirror["data"]["markedOnly"] = True
            for item in sources:
                item["azure.planar-source"] = component("azure.planar-source", {"enabled": True})
        nodes.append(node("transport-mirror", center, (90, 0, 0), components=[mirror]))
    require(len({item["id"] for item in nodes}) == len(nodes), "Duplicate transport components")
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--scale", type=float, default=.375)
    parser.add_argument("--intensity", type=float, default=1.)
    parser.add_argument("--distance", type=float)
    parser.add_argument("--max-roughness", type=float)
    parser.add_argument("--filter-radius", type=int, default=3)
    parser.add_argument("--moving-sources", action="store_true")
    parser.add_argument("--disable-bounce", action="store_true")
    parser.add_argument("--disable-plane", action="store_true")
    args = parser.parse_args()
    original, info = derive(args.project)
    candidate = apply(original, info, not args.disable_bounce, not args.disable_plane, args.scale,
                      args.intensity, args.distance, moving_sources=args.moving_sources,
                      max_roughness=args.max_roughness, filter_radius=args.filter_radius)
    with args.output.open("x", encoding="utf-8") as stream:
        json.dump(candidate, stream, indent=2, ensure_ascii=False, allow_nan=False)
        stream.write("\n")
    print(json.dumps({**info, "patches": len(info["patches"]), "output": digest(args.output)}, indent=2))
