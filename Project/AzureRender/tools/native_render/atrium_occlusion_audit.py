"""Check the native visibility producers, reconstruction and material limits offline."""
import struct
from pathlib import Path

import cv2
import numpy as np

from .atrium_lighting_profile import digest, read, require
from .atrium_sun_probe import LIGHT_PROGRAM

COMPUTE_PROGRAMS = {
    8644: "2e550ea6d801d17f8dbaa48d48b469aeaa9dc73c3a7ed2a3d1defe5fa890e5c8",
    8653: "4133ea4003cf3d9024f5d15b953c6bc1d53a992fc29734f1bd9028e9c2e45867",
    8662: "06e2909e6aa226c6b242cbb69c6af439e86569af975d3da466055c1343a487df",
    8671: "7d7b9b6dbcac152677128606fd864494ee3255216af4fcad6c3113407f48ac31",
    8680: "3fa19e47e4fb874ebce3e062d1cc8b631f633a0927721ac39df4507125ddecc1",
}
EDGES = (
    (8644, 0, 8653, 1, 15785),
    (8644, 1, 8662, 1, 15777),
    (8644, 1, 8671, 1, 15777),
    (8653, 0, 8662, 0, 16443),
    (8662, 0, 8671, 0, 15781),
    (8671, 0, 8680, 0, 15785),
    (8680, 0, 8912, 5, 15821),
)


def reconstruct(half):
    """Linear half-size sampling at a pixel center and four diagonal neighbors."""
    require(half.dtype == np.uint8 and half.ndim == 2 and half.size > 0, "Expected non-empty R8 plane")
    height, width = half.shape
    border = np.pad(half.astype("f"), 1, mode="edge")
    image = cv2.resize(border, (width*2+4, height*2+4), interpolation=cv2.INTER_LINEAR)
    value = np.zeros((height*2, width*2), "f")
    for x, y in ((0, 0), (1, 1), (-1, -1), (-1, 1), (1, -1)):
        value += image[y+2:y+2+height*2, x+2:x+2+width*2]
    return np.rint(value*.2).astype(np.uint8)


def stages(report):
    require(report["frame"] == 3534 and report["status"] == "passed" and not report["warnings"]
            and not report["omitted"], "Incomplete visibility replay")
    kernels = {k: report["events"][str(k)]["stages"][f"{k}-cs"] for k in COMPUTE_PROGRAMS}
    kernels[8912] = report["events"]["8912"]["stages"]["8912-ps"]
    require(all(kernels[k]["binary"] == code for k, code in COMPUTE_PROGRAMS.items())
            and kernels[8912]["binary"] == LIGHT_PROGRAM, "Changed occlusion programs")
    return kernels


def check_links(kernels, planes):
    for src, output, dst, slot, resource in EDGES:
        write = kernels[src]["outputs"][str(output)]
        view = kernels[dst]["resources"][str(slot)]
        a, b = (planes[f"{k}-{resource}"] for k in (src, dst))
        expected = [2560, 1440] if dst == 8912 else [1280, 720]
        fmt = "R16G16B16A16_FLOAT" if resource == 16443 else "R8_UNORM"
        require(write == view == [str(resource), fmt, *expected, 1] and a[1:] == b[1:]
                and a[3:] == [fmt, *expected], "Different visibility plane, mip or attachment")
    require(kernels[8912]["resources"]["26"] == ["15855", "R10G10B10A2_UNORM", 2560, 1440, 1],
            "Wrong material occlusion input")


def combine(screen, material):
    require(screen.dtype == np.uint8 and material.dtype == np.dtype("<u4")
            and screen.shape == material.shape and screen.ndim == 2, "Mismatched occlusion input")
    # The renderer and the source capture have opposite storage row orders.
    screen = screen[::-1].astype("f") / 255.
    baked = ((material[::-1] >> 10) & 1023).astype("f") / 1023.
    return screen, baked, np.minimum(screen, baked)


def audit(root, bounds):
    root = Path(root)
    report = read(root / "receipt.json")
    planes = report["planes"]
    shaders = stages(report)
    check_links(shaders, planes)
    verified = {}

    def payload(ref):
        leaf, count, key = ref[:3]
        path = root / leaf
        require(Path(leaf).name == leaf and path.resolve().parent == root.resolve()
                and 0 < count <= 32_000_000 and path.stat().st_size == count, "Invalid sample reference")
        if leaf not in verified:
            verified[leaf] = digest(path)
        require(verified[leaf] == key, "Occlusion replay payload changed")
        return path

    for src, _, dst, _, key in EDGES:
        for stage in (src, dst):
            payload(planes[f"{stage}-{key}"])
    for engine in shaders.values():
        payload(engine["program"])
    constants = payload(shaders[8912]["buffers"]["1"]).read_bytes()
    require(struct.unpack_from("<f", constants, 30*16)[0] == 1., "Screen visibility disabled")
    params = np.fromfile(payload(shaders[8644]["buffers"]["1"]), "<f")
    require(params.size == 20 and np.isfinite(params).all()
            and params[16:18].tolist() == [1280., 720.], "Unexpected horizon input")
    half = np.fromfile(payload(planes["8680-15785"]), "u1").reshape(720, 1280)
    full = np.fromfile(payload(planes["8912-15821"]), "u1").reshape(1440, 2560)
    packed = np.fromfile(payload(planes["8912-15855"]), "<u4").reshape(1440, 2560)
    error = np.abs(reconstruct(half).astype("i2") - full)
    require(error.max() <= 1, "Unexpected reconstruction residual")
    ao, baked, combined = combine(full, packed)
    rows = {}
    for name, (x0, y0, x1, y1) in bounds.items():
        require(0 <= x0 < x1 <= 2560 and 0 <= y0 < y1 <= 1440, "Invalid region")
        region = np.s_[y0:y1, x0:x1]
        avg = lambda x: float(np.mean(x[region], dtype="d"))
        rows[name] = dict(screen=avg(ao), material=avg(baked), combined=avg(combined),
                          reduction=avg(baked-combined), pixels=int(combined[region].size))
    return dict(programs={str(k): v["binary"] for k, v in shaders.items()}, settings=params.tolist(),
                samples=verified, regions=rows, pixels=int(error.size), maximum=int(error.max()),
                exact=int(np.count_nonzero(error == 0)), meanError=float(error.mean()))
