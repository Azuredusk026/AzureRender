"""Reconstruct the half-resolution projected reflection inputs without reading a color image."""
import argparse
import hashlib
import json
from pathlib import Path

import numpy as np

from .atrium_lighting_profile import digest, read, require

IDENTITY = "5dad5eac24f8a7da1c805d7316d4e89154908d568ea27104ce6b31f3a83ed823"


def load_inputs(folder):
    receipt = read(folder / "receipt.json")
    require(receipt["frame"] == 3534 and receipt["status"] == "passed" and not receipt["warnings"],
            "Incomplete reflection inputs")
    shader = receipt["events"]["8691"]["stages"]["8691-cs"]
    planes = {k: v for k, v in receipt["planes"].items() if k.startswith("8691-")}
    payload = json.dumps([shader, planes], sort_keys=True, separators=(",", ":")).encode()
    require(hashlib.sha256(payload).hexdigest() == IDENTITY, "Unverified reflection signal bindings")

    def checked(record):
        filename, size, expected = record[:3]
        path = folder / filename
        require(path.stat().st_size == size and digest(path) == expected, "Changed source plane or constants")
        return path

    def texture(key, dtype):
        record = planes[f"8691-{key}"]
        return np.memmap(checked(record), dtype, mode="r", shape=(record[5], record[4]))

    camera, lens, trace = [np.fromfile(checked(shader["buffers"][str(i)]), "<f4").reshape(-1, 4)
                           for i in range(3)]
    depth = texture(15849, np.dtype([("z", "<f4"), ("mask", "<u4")]))
    require(not np.any(depth["mask"] & 4), "Unexpected stencil override")
    normal = texture(15834, "<u4")
    require(planes["8691-15771"] == planes["8691-15834"], "A second input layer is present")
    inputs = dict(depth=depth["z"], normal=normal, camera=camera, lens=lens, trace=trace)
    expected = dict(depth=texture(16447, "<f4"), surface=texture(16497, "<u4"),
                    budget=texture(15777, "u1"), weight=texture(15781, "u1"))
    return inputs, expected


def coordinates(source, target, precision, bottom=False):
    """Use the selected normalized fixed-point grid before scaling to source texels."""
    require(0 < source <= 8192 and target in (source, max(1, source//2)), "Unexpected source extent")
    require(precision == 0 or 13 <= precision <= 23, "Unsupported sampling precision")
    index = np.arange(target, dtype=np.int64)
    if not precision:
        return (2*index+1)*source//(2*target)
    uv = (index.astype(np.float32)+.5)*np.float32(1/target)
    address = (np.floor(uv.astype(float)*(1 << precision)).astype(np.int64)*source) >> precision
    return source-1-address[::-1] if bottom else address


def unit(x):
    return x / np.maximum(np.linalg.norm(x, axis=-1, keepdims=True), 1.e-12)


def fold(xz):
    return (1.-np.abs(xz[..., ::-1]))*np.where(xz < 0, -1., 1.)


def unpack(packed):
    """Decode octahedral XZ with positive signs on folded zero components."""
    p = np.stack([(packed >> shift) & 1023 for shift in (0, 10, 20)], -1)/1023.
    xz = p[..., :2]*2.-1.
    y = 1.-np.sum(np.abs(xz), -1)
    xz = np.where((y < 0)[..., None], fold(xz), xz)
    return unit(np.stack([xz[..., 0], y, xz[..., 1]], -1)), p[..., 2]


def repack(normal, roughness):
    projected = normal[..., ::2]/np.sum(np.abs(normal), -1)[..., None]
    octa = np.where(normal[..., 1, None] <= 0, fold(projected), projected)
    values = np.rint((octa*.5+.5)*1023).astype("<u4")
    return values[..., 0] | (values[..., 1] << 10) | (np.rint(roughness*1023).astype("<u4") << 20)


def eligibility(normal, roughness, depth, y, x, camera, lens, trace):
    uv = (np.stack([x, y], -1)+.5)*trace[0, 2:]
    clip = np.concatenate((uv*2.-1., depth[..., None], np.ones_like(depth[..., None])), -1)
    view = unit((clip @ camera[12:16, :3])*[1, -1, 1])
    cosine = np.abs(np.sum((normal @ camera[:3, :3])*view, -1))
    angle = 1.-np.clip(cosine*trace[1, 2]+trace[1, 3], 0, 1)
    v = np.clip((roughness-.2)*2.5, 0, 1)
    distance = 1./(depth*lens[2, 2]+lens[2, 3])
    far = np.where(roughness < .1, 1., np.clip((100.-distance)*.1, 0., 1.))
    weight = np.where(depth > 0, angle*(1.-v*v*(3.-2.*v))*far, 0.)
    budget = np.where(weight >= .001, np.where(roughness < .3, 255, np.where(roughness < .6, 2, 0)), 0)
    return budget, weight


def reconstruct(depth, normal, camera, lens, trace):
    h, w = depth.shape
    require(normal.shape == depth.shape and (h, w) == (1440, 2560), "Wrong surface layout")
    require(np.all(np.isfinite(depth)) and np.all((depth >= 0) & (depth <= 1)), "Invalid device depth")
    reduced = depth.reshape(h//2, 2, w//2, 2).max((1, 3))
    ix = coordinates(w, w//2, 21)
    iy = coordinates(h, h//2, 21)
    # The source and the reference outputs share the same lower-left memory origin.
    chosen = normal[np.ix_(iy, ix)]
    surface = np.empty_like(chosen)
    weight = np.empty_like(reduced, dtype=float)
    budget = np.empty_like(reduced, dtype=np.uint8)
    for start in range(0, h//2, 48):
        stop = min(start+48, h//2)
        y, x = np.mgrid[start:stop, :w//2]
        batch = slice(start, stop)
        vectors, rough = unpack(chosen[batch])
        surface[batch] = repack(vectors, rough)
        budget[batch], weight[batch] = eligibility(vectors, rough, reduced[batch], y, x, camera, lens, trace)
    return dict(depth=reduced, surface=surface, budget=budget, weight=weight)


def audit(folder):
    inputs, expected = load_inputs(folder)
    result = reconstruct(**inputs)
    # Upper-left (2*x+1, 2*y+1) maps to column 1 and row 0 in a lower-left block.
    before = inputs["normal"][0::2, 1::2]
    control = repack(*unpack(before))
    report = dict(inputs=IDENTITY, receipt=digest(folder / "receipt.json"), depthConvention="reverse",
                  traceSize=inputs["trace"][0, :2].astype(int).tolist(), regions={})
    y, x = np.indices(result["depth"].shape)
    center = (498 <= x) & (x < 793) & (17 <= y) & (y < 242)
    for name, selected in (("center", center), ("withheld", ~center)):
        size = int(selected.sum())
        counts = {k: int((result[k][selected] == expected[k][selected]).sum())
                  for k in ("depth", "surface", "budget")}
        require(min(counts.values()) == size, "Depth, packed normal or step class differs")
        w = result["weight"][selected]
        actual = expected["weight"][selected].astype(float)
        direct = np.abs(np.rint(w*255)-actual)
        # Record the diagnostic precision hypothesis separately. The portable
        # path does not assume a particular device's normalized storage rounding.
        reduced = np.abs(np.rint(np.floor(w*4096.)*(255./4096.))-actual)
        require(direct.max() <= 1., "Confidence exceeded one UNORM8 step")
        report["regions"][name] = dict(pixels=size, matches=counts,
            centerDepthMatches=int((inputs["depth"][0::2, 1::2][selected] == expected["depth"][selected]).sum()),
            centerSurfaceMatches=int((control[selected] == expected["surface"][selected]).sum()),
            weightMatches=int((direct == 0.).sum()), maxWeightError=int(direct.max()),
            meanWeightError=float(direct.mean()), fixed12Matches=int((reduced == 0.).sum()))
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("receipt", type=Path)
    args = parser.parse_args()
    report = audit(args.source)
    with args.receipt.open("x", encoding="utf-8") as output:
        json.dump(report, output, indent=2, allow_nan=False)
        output.write("\n")


if __name__ == "__main__":
    main()
