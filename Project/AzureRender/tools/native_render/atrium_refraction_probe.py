"""Replay transparent screen sampling in local and captured texture coordinates."""

import argparse
import hashlib
import io
import json
from pathlib import Path
import zlib

import cv2
import numpy as np
from PIL import Image

from ..retarget_animation import read_glb
from .atrium_cargo_probe import encode, mip_levels, mip_sample
from .atrium_lighting_profile import SOURCE, accessor, digest, read, require, world_transform
from .atrium_normal_probe import convert, frame, visible_samples
from .atrium_surface_audit import checked_path, unit


# These windows and captures are used only for offline diagnostics. No screen
# coordinates or captured frame data are passed to the player or material.
CROP = (640, 742, 1882, 914)
EVENTS = (9931, 10067, 10225, 10570, 10635, 10654)
CONSTANTS = "ec6ac09eb61a80de0360e447ad00ab43afeabd1d60887a8bee0c44b13c7c49cb"


def luminance(packed):
    """R11G11B10 and half float have the same exponent range."""
    r = ((packed & 2047) << 4).astype("<u2").view("<f2").astype(float)
    g = (((packed >> 11) & 2047) << 4).astype("<u2").view("<f2").astype(float)
    b = ((packed >> 22) << 5).astype("<u2").view("<f2").astype(float)
    return r * .2126 + g * .7152 + b * .0722


def background(points, offsets, surface, depth, image):
    """Sample the full, quarter or unshifted point in top-down coordinates."""
    require(points.shape == offsets.shape == (len(surface), 2) and depth.shape == image.shape
            and np.isfinite(points).all() and np.isfinite(offsets).all()
            and np.isfinite(surface).all() and np.all(surface > 0), "Invalid sample inputs")
    for positions in (points, points + offsets):
        require(np.all((positions >= 0) & (positions < np.asarray(depth.shape[::-1])-1)),
                "Expected interior refraction points")

    def unobstructed(shift):
        x, y = np.rint(points + shift).astype(int).T
        return depth[y, x] >= surface

    factor = np.where(unobstructed(offsets), 1., np.where(unobstructed(offsets * .25), .25, 0.))
    target = points + offsets * factor[:, None]
    x, y = target.astype(int).T
    dx, dy = (target - np.floor(target)).T
    row0 = (1-dx) * image[y, x] + dx * image[y, x+1]
    row1 = (1-dx) * image[y+1, x] + dx * image[y+1, x+1]
    return row0*(1-dy) + row1*dy, factor


def convert_uv(transform):
    require(np.shape(transform) == (4,) and np.isfinite(transform).all(), "Invalid texture transform")
    sx, sy, ox, oy = transform
    return [sx, sy, ox, 1. - sy - oy]


def field(doc, binary, index):
    texture = doc["textures"][index]
    source = texture["source"]
    image = doc["images"][source]
    view = doc["bufferViews"][image["bufferView"]]
    start = view.get("byteOffset", 0)
    require(0 <= source < len(doc["images"]) and image.get("mimeType") == "image/png"
            and view["buffer"] == 0 and start >= 0 and start + view["byteLength"] <= len(binary)
            and sum(tex["source"] == source for tex in doc["textures"]) == 1,
            "Unexpected shared or external input")
    data = binary[start:start+view["byteLength"]]
    with Image.open(io.BytesIO(data)) as im:
        require(im.format == "PNG" and im.mode == "RGBA", "Expected a local RGBA8 image")
        return np.array(im), hashlib.sha256(data).hexdigest()


def corrected_glass(path, constants, *, refraction=True, normal=False):
    """Rebase distortion and face orientation while retaining all original buffers."""
    doc, chunks = read_glb(path)
    binary, = [data for kind, data in chunks if kind == 0x004E4942]
    material, = doc["materials"]
    require(material["doubleSided"] and material["alphaMode"] == "BLEND"
            and material["name"] == "M_common_glass+1_001_02", "Unexpected refractive material")
    profile = material["extras"]["azureRenderMaterial"]
    glass = profile["sceneRefraction"]
    require(profile["features"] == ["scene-refraction"] and glass["texture"] == 4
            and glass["uvTransform"] == [.7, .7, 0, 0] and glass["contribution"] == .8
            and glass["brightness"] == .45 and glass["distortionStrength"] == .0008,
            "Prior refraction settings changed")
    material["doubleSided"] = False
    if refraction:
        require(constants.shape == (32, 4) and constants[22, 0] == 1
                and list(constants[24]) == glass["tint"], "Invalid refraction constants")
        glass["uvTransform"] = convert_uv(constants[25].astype(float))
        glass["distortionStrength"] = float(constants[22, 1])
        glass["contribution"] = float(constants[23, 1])
        glass["brightness"] = float(constants[23, 2])
        # The V flip changes the lookup origin and the sign of the sampled
        # screen displacement. The two conversions are independent.
        pixels, _ = field(doc, binary, glass["texture"])
        pixels[:, :, 1] = 255 - pixels[:, :, 1]
        stream = io.BytesIO()
        Image.fromarray(pixels).save(stream, format="PNG", compress_level=6)
        data = stream.getvalue()
        image = doc["images"][doc["textures"][glass["texture"]]["source"]]
        image["bufferView"] = len(doc["bufferViews"])
        doc["bufferViews"].append(dict(buffer=0, byteOffset=len(binary), byteLength=len(data)))
        binary += data
        doc["buffers"][0]["byteLength"] = len(binary)
    raw = encode(doc, binary)
    if normal:
        _, identity = field(doc, binary, material["normalTexture"]["index"])
        raw = convert(raw, material["name"], identity)
    return raw


def basis_check(positions, normals, uv, indices, transform, post, screen, reference):
    """Verify corner correspondence independently of vertex and index ordering."""
    require(post.ndim == 2 and post.shape[1] == 26 and len(post) and np.isfinite(post[:, :15]).all(),
            "Expected native mesh outputs")
    axes = transform[:3, :3]
    tangent, sign = frame(positions, normals, uv, indices)
    n = unit(normals @ np.linalg.inv(axes))
    t = unit(tangent @ axes.T)
    b = np.cross(n, t) * sign[:, None] * np.sign(np.linalg.det(axes))
    a = unit(post[:, 8:11] * [-1, 1, 1])
    u = unit(post[:, 11:14] * [-1, 1, 1])
    v = unit(np.cross(post[:, 8:11], post[:, 11:14]) * post[:, 14:15] * [-1, 1, 1])
    coords = post[:, 4:6] * [1, -1] + [0, 1]
    distance = np.linalg.norm(coords[:, None]-uv, axis=2)
    match = (distance + np.linalg.norm(a[:, None]-n, axis=2)*.1).argmin(axis=1)
    require(distance[np.arange(len(match)), match].max() < 1.e-5, "Unexpected UV correspondence")
    screen_error = float(np.linalg.norm(screen[match]-reference, axis=1).max())
    require(screen_error < .05, "Screen-space vertex mismatch")
    metrics = dict(maxPixels=screen_error)
    for key, native, local in (("normal", a, n), ("tangent", u, t), ("bitangent", v, b)):
        dot = (native*local[match]).sum(1)
        metrics[key] = dict(minimum=float(dot.min()), maximum=float(dot.max()), median=float(np.median(dot)))
    metrics["count"] = len(match)
    return metrics


def visible(root, scene, camera, key, depth, post):
    path = checked_path(root, key)
    doc, chunks = read_glb(path)
    binary, = [data for kind, data in chunks if kind == 0x004E4942]
    primitive, = doc["meshes"][0]["primitives"]
    p, n, uv = [accessor(doc, binary, primitive["attributes"][k]).astype(float)
                for k in ("POSITION", "NORMAL", "TEXCOORD_0")]
    indices = accessor(doc, binary, primitive["indices"]).reshape(-1, 3)
    asset_id = read(path.with_suffix(".glb.azmeta"))["id"]
    resource, = [r["id"] for r in scene["resources"] if r["asset"] == asset_id]
    lens = camera["cameraLens"]
    eye = np.array(camera["qaCameraPosition"])
    forward = unit(np.asarray(camera["qaCameraTarget"]) - eye)
    right = unit(np.cross(forward, camera["cameraUp"]))
    axes = np.stack([right, unit(np.cross(right, forward)), forward], axis=1)
    x, y, end_x, end_y = CROP
    half = np.asarray(depth.shape[::-1])*.5
    focal = half[1]/np.tan(.5*lens["verticalFovRadians"])
    center = half*(1+np.asarray(lens["offsetNdc"])) - [x, y]
    opaque = depth[y:end_y, x:end_x]
    mask = np.ones_like(opaque, dtype=bool)
    for node in scene["nodes"]:
        if node.get("resourceId") != resource:
            continue
        require(not node.get("materialSlots") and node["components"]["azure.renderable"]["data"]["visible"],
                "Overridden or hidden glass")
        matrix = world_transform(scene, node)
        world = matrix[:3, :3]
        view = (p @ world.T + matrix[:3, 3] - eye) @ axes
        faces = view[indices]
        cross = np.cross(faces[:, 1]-faces[:, 0], faces[:, 2]-faces[:, 0])
        sign = (cross*faces[:, 0]).sum(1)*np.sign(np.linalg.det(world))
        rows = []
        for side in (1, -1):
            triangles = indices[sign*side > 0]
            require(len(triangles), "Missing shell interface")
            # This stage retains both sides. Reject hidden intersections by
            # comparing interpolated camera distance with opaque depth below.
            hits = visible_samples(view, np.c_[uv, view[:, 2]], triangles, mask, opaque,
                                   focal, center, .1, lens["farPlane"]+1)
            xx, yy = hits[:, :2].T.astype(int)
            rows.append(hits[hits[:, 4] <= opaque[yy, xx]+.001])
        if len(rows[0]):
            # Identify the captured instance by the projected mesh, before
            # checking every output corner and its interpolated UV frame.
            screen = view[:, :2]/view[:, 2:] * [focal, -focal] + center + [x, y]
            reference = (1 + post[:, :2]/post[:, 3:4])*half
            same = all(np.max(abs(fn(screen, axis=0)-fn(reference, axis=0))) < .05
                       for fn in (np.min, np.max))
            basis = basis_check(p, n, uv, indices, matrix, post, screen, reference) if same else None
            yield node["id"], rows, basis


def measure(rows, before, after, depth, image, alpha, distortion, constants, bias):
    x, y = rows[:, :2].T.astype(int)
    single = np.bincount(x+y*before.shape[1])[x+y*before.shape[1]] == 1
    keep = single & (before[y, x] != after[y, x])
    x, y = x[keep], y[keep]
    uv, z = rows[keep, 2:4], rows[keep, 4]
    mip, keep = mip_levels(x, y, uv, before.shape, alpha.shape[::-1])
    x, y, uv, z = x[keep], y[keep], uv[keep], z[keep]
    values = mip_sample(np.repeat(alpha[:, :, None], 3, axis=2), uv, np.clip(mip+bias, 0, 6))[:, 0]
    # The dominant uniform transmission plateau has no specular contribution.
    # Isolate that plateau to avoid texture edges and differing opaque panels.
    opacity = float(np.median(values))
    require(0 < opacity < constants[23, 1], "No pure transmission plateau")
    clean = np.abs(values - opacity) < .001
    x, y, uv, z = x[clean], y[clean], uv[clean], z[clean]
    opacity = values[clean]
    points = np.c_[x+CROP[0], y+CROP[1]]
    source = (luminance(after)[y, x] - (1-opacity)*luminance(before)[y, x])/opacity
    valid = np.zeros_like(before, dtype=np.float32)
    valid[y, x] = 1.
    inner = cv2.blur(valid, (3, 3))[y, x] > .99
    require(inner.sum() >= 256, "Insufficient interior samples")
    result = dict(samples=len(x), interior=int(inner.sum()))
    scale = np.log2(distortion.shape[0] / alpha.shape[0] * constants[25, 1])
    for case, transform, strength, direction in (
            ("prior", constants[25], .0008, 1),
            ("partial", convert_uv(constants[25]), constants[22, 1], 1),
            ("converted", convert_uv(constants[25]), constants[22, 1], -1)):
        coords = uv*transform[:2]+transform[2:]
        field_xy = mip_sample(distortion, coords, np.clip(mip[clean]+scale+bias, 0, 6))[:, :2]
        offsets = field_xy*strength*image.shape[::-1]*[1, direction]
        prediction, factor = background(points, offsets, z, depth, image)
        residual = source-constants[23, 2]*prediction
        buffer = np.zeros_like(valid)
        buffer[y, x] = residual
        detail = np.abs(residual-cv2.blur(buffer, (3, 3))[y, x])[inner]
        result[case] = dict(correlation=float(np.corrcoef(source, prediction)[0, 1]),
                            residualDetail=float(detail.mean()), p95=float(np.percentile(detail, 95)),
                            fallback=int((factor != 1).sum()))
    return result


def replay_inputs(source):
    log = read(source / "scope.json")
    state = read(source / "events.json")
    require(log["status"] == "passed", "Incomplete capture")
    checks, pairs = {}, {}
    width, height = CROP[2]-CROP[0], CROP[3]-CROP[1]
    for event in EVENTS:
        key = str(event)
        record = log["events"][key]
        raster = state[key]["rasterizer"]["state"]
        require(raster["frontCCW"] and raster["cullMode"] == 2
                and record["z"] == "CompareFunction.GreaterEqual" and record["blend"][0] ==
                ["BlendMultiplier.SrcAlpha", "BlendMultiplier.InvSrcAlpha", "BlendOperation.Add"],
                "Unexpected shell rasterization or composition")
        for slot in (1, 3):
            name = f"{event}PS{slot}.cb"
            checks[name] = digest(source / name)
            require(checks[name] == record[name][1], "Changed capture constants")
        require(checks[key+"PS3.cb"] == CONSTANTS, "Different material input")
        pair = []
        for frame_id in (event-1, event):
            name = f"{frame_id}.rtz"
            checks[name] = digest(source / name)
            require(checks[name] == record[str(frame_id)][1], "Changed color buffer")
            pixels = np.frombuffer(zlib.decompress((source / name).read_bytes()), "<u4", width*height)
            pair.append(pixels.reshape(height, width))
        pairs[event] = pair
    for slot in ("15742", "15858"):
        name = slot+".raw"
        checks[name] = digest(source / name)
        require(checks[name] == log["events"]["10635"][slot][1][1], "Changed opaque input")
    depth = np.fromfile(source / "15742.raw", "<f4").reshape(1440, 2560)[::-1]
    depth = 1./(9.9999*depth + .0001)
    image = luminance(np.fromfile(source / "15858.raw", "<u4").reshape(1440, 2560)[::-1])
    constants = np.fromfile(source / "10635PS3.cb", "<f4").reshape(-1, 4)
    bias = {ev: float(np.fromfile(source / f"{ev}PS1.cb", "<f4").reshape(-1, 4)[26, 0]) for ev in EVENTS}
    return checks, pairs, depth, image, constants, bias


def evaluate(root, source, post_file, manifest, mode):
    level = root / "project/neutral/playable.azurelevel"
    require(digest(level) == SOURCE, "Expected the verified level")
    scene = read(level)
    checks, pairs, depth, image, constants, bias = replay_inputs(source)
    post = np.fromfile(post_file, "<f4").reshape(-1, 26)
    camera = read(manifest)
    require(camera["cameraLens"]["projection"] == "perspective"
            and (camera["width"], camera["height"]) == (2560, 1440) and not camera["qaDisableFaceCulling"],
            "Incorrect camera or culling")
    receipt = read(source / "glass.json")["after"]
    assets, results = {}, []
    basis = None
    for key, expected in receipt.items():
        path = checked_path(root, key)
        require(digest(path) == expected, "Changed shell mesh")
        doc, chunks = read_glb(path)
        binary, = [data for kind, data in chunks if kind == 0x004E4942]
        candidates = list(visible(root, scene, camera, key, depth, post))
        if not candidates:
            continue
        material, = doc["materials"]
        base, color_id = field(doc, binary, material["pbrMetallicRoughness"]["baseColorTexture"]["index"])
        offsets, distortion_id = field(doc, binary, material["extras"]["azureRenderMaterial"]["sceneRefraction"]["texture"])
        alpha = base[:, :, 3].astype("f")/255.
        distortion = offsets[:, :, :3].astype("f")/127.5-1.
        proof = None
        for node, (front, back), match in candidates:
            x, y = front[:, :2].T.astype(int)
            sizes = {ev: int(np.sum(a[y, x] != b[y, x])) for ev, (a, b) in pairs.items()}
            event = max(sizes, key=sizes.get)
            require(sizes[event] > .99*len(front), "Insufficient native draw coverage")
            if match is not None:
                require(basis is None and event == 10635 and match["normal"]["minimum"] > .99
                        and match["tangent"]["minimum"] > .5 and match["bitangent"]["maximum"] < -.5,
                        "Incorrect or ambiguous tangent orientation")
                basis = proof = match
            row = measure(front, *pairs[event], depth, image, alpha, distortion, constants, bias[event])
            require(row["converted"]["correlation"] > .7 and row["converted"]["residualDetail"] <
                    .7*row["prior"]["residualDetail"], "Transmission evidence not confirmed")
            results.append(dict(node=node, event=event, matched=sizes[event], front=len(front), back=len(back),
                                **row))
        flip_normal = mode == "both" and proof is not None
        data = corrected_glass(path, constants, refraction=mode != "facing", normal=flip_normal)
        assets[key] = dict(source=expected, color=color_id, distortion=distortion_id,
                           normalConverted=flip_normal, output=hashlib.sha256(data).hexdigest())
    require(basis is not None and len(results) == 8 and {row["event"] for row in results} == set(EVENTS),
            "Incomplete glass correspondence")
    return dict(sourceLevel=SOURCE, inputs=checks, manifest=digest(manifest), post=digest(post_file),
                mode=mode, basis=basis, surfaces=results, assets=assets)


def assemble(root, source, report):
    require(report["mode"] in ("facing", "transport", "both") and len(report["assets"]) == 2,
            "Unexpected glass recipe")
    constants = source / "10635PS3.cb"
    require(digest(constants) == CONSTANTS, "Changed material constants")
    cb = np.fromfile(constants, "<f4").reshape(-1, 4)
    result = {}
    for key, row in report["assets"].items():
        path = checked_path(root, key)
        require(digest(path) == row["source"], "Changed glass input")
        raw = corrected_glass(path, cb, refraction=report["mode"] != "facing", normal=row["normalConverted"])
        require(hashlib.sha256(raw).hexdigest() == row["output"], "Rebuilt glass digest differs")
        result[key] = raw
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("root", "source", "post", "manifest", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--mode", choices=("facing", "transport", "both"), default="both")
    parser.add_argument("--overlays", type=Path)
    args = parser.parse_args()
    cv2.setNumThreads(1)
    result = evaluate(args.root, args.source, args.post, args.manifest, args.mode)
    if args.overlays is not None:
        files = assemble(args.root, args.source, result)
        args.overlays.mkdir(parents=True, exist_ok=False)
        for key, raw in files.items():
            target = args.overlays / key
            target.parent.mkdir(parents=True, exist_ok=True)
            with target.open("xb") as stream:
                stream.write(raw)
    with args.output.open("x", encoding="utf-8") as stream:
        json.dump(result, stream, indent=2, ensure_ascii=False, allow_nan=False)
        stream.write("\n")
