"""核对环境库文件，或从本地全景生成单个条目的预览与漫反射系数。"""

import argparse
import hashlib
import json
import math
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[3] / "assets_public/studiolights/world"


def fingerprint(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def paths(folder, item):
    key = item["id"]
    image = item["image"]
    if not re.fullmatch(r"[a-z0-9_-]{1,120}", key) or not re.fullmatch(r"[\w-]+\.(exr|jpg)", image):
        raise ValueError(f"环境编号或文件名无效，{key}")
    return folder / image, folder / "previews" / (key + ".exr")


def verify(folder, catalog):
    if catalog["schemaVersion"] != 1 or not 0 < len(catalog["worlds"]) <= 256:
        raise ValueError("环境清单版本或条目数量无效")
    ids = set()
    total = 0
    for item in catalog["worlds"]:
        image, preview = paths(folder, item)
        key = item["id"]
        if key in ids or any(not item[field].strip() for field in
                             ("group", "title", "english", "name", "author", "url", "license")):
            raise ValueError(f"环境编号重复或缺少来源，{key}")
        ids.add(key)
        if image.stat().st_size != item["bytes"] or not 0 < item["bytes"] <= 64 * 1024**2:
            raise ValueError(f"环境图大小不符，{image}")
        if fingerprint(image) != item["sha256"] or fingerprint(preview) != item["previewSha256"]:
            raise ValueError(f"环境图或预览变更，请复核后重新生成，{key}")
        icon = preview.with_suffix(".png")
        if fingerprint(icon) != item["sphereSha256"]:
            raise ValueError(f"材质球缩略图已变更，{key}")
        sh = item["diffuse"]
        if len(sh) != 9 or not all(len(rgb) == 3 and all(map(math.isfinite, rgb)) for rgb in sh):
            raise ValueError(f"漫反射系数无效，{key}")
        total += item["bytes"] + preview.stat().st_size + icon.stat().st_size
    print(f"已核对 {len(ids)} 组全景与预览，共 {total / 1024**2:.2f} MiB")


def project(rgb):
    """在等距柱状图上积分，使用余弦卷积后的二阶实球谐基。"""
    import numpy as np
    h, w = rgb.shape[:2]
    phi = ((np.arange(w) + .5) / w - .5) * np.pi * 2
    theta = (np.arange(h) + .5) / h * np.pi
    ring = np.sin(theta)[:, None]
    x = ring * np.cos(phi)
    y = np.cos(theta)[:, None] * np.ones_like(x)
    z = ring * np.sin(phi)
    basis = np.stack([np.ones_like(x), 2*x, 2*y, 2*z, 3.75*x*y, 3.75*y*z,
                      3.75*z*x, .9375*(x*x-z*z), .3125*(3*y*y-1)])
    result = np.einsum("iyx,yxc->ic", basis * ring, rgb.astype(np.float64)) / (np.sum(ring) * w)
    return [[round(float(value), 7) for value in term] for term in result]


def save_sphere(rgb, path):
    """在球面法线的反射方向取样。每个像素计算 16 个覆盖样本。"""
    import cv2
    import numpy as np
    side, samples = 80, 4
    axis = ((np.arange(side * samples, dtype=np.float32) + .5) / samples - side * .5) / 39
    x, y = np.meshgrid(axis, -axis)
    depth = 1 - x*x - y*y
    z = np.sqrt(np.maximum(0, depth))
    u = .5 + np.arctan2(1 - 2*z*z, -2*x*z) / (2*np.pi)
    v = np.arccos(np.clip(2*y*z, -1, 1)) / np.pi
    h, w = rgb.shape[:2]
    ray = cv2.remap(np.ascontiguousarray(rgb, np.float32), u*w-.5, np.clip(v*h-.5, 0, h-1),
                    cv2.INTER_LINEAR, borderMode=cv2.BORDER_WRAP)
    light = np.maximum(ray * .9, 0)
    color = np.clip(light*(2.51*light+.03) / (light*(2.43*light+.59)+.14), 0, 1)
    coverage = (depth > 0).astype(np.float32)
    alpha = cv2.resize(coverage, (side, side), interpolation=cv2.INTER_AREA)
    mean = cv2.resize(color*coverage[:, :, None], (side, side), interpolation=cv2.INTER_AREA)
    c = mean / np.maximum(alpha[:, :, None], 1e-5)
    srgb = np.where(c <= .0031308, c*12.92, 1.055*c**(1/2.4)-.055)
    pixels = np.dstack((srgb[:, :, ::-1], alpha))
    ok, data = cv2.imencode(".png", np.rint(pixels*255).clip(0, 255).astype(np.uint8))
    if not ok:
        raise ValueError(f"无法编码材质球缩略图，{path}")
    path.write_bytes(data.tobytes())
    return fingerprint(path)


def refresh(root, item):
    import cv2
    import numpy as np
    import OpenEXR
    image, preview = paths(root, item)
    size = image.stat().st_size
    if not 0 < size <= 64 * 1024**2:
        raise ValueError("源图超出引擎的 64 MiB 编码预算")
    if image.suffix == ".exr":
        channels = OpenEXR.File(str(image)).channels()
        pixels = (channels.get("RGB") or channels["RGBA"]).pixels[:, :, :3]
        if pixels.dtype != np.float16 and pixels.shape[1] > 4096:
            raise ValueError("8K 全景请使用半精度 RGB EXR")
        pixels = pixels.astype(np.float32)
    else:
        pixels = cv2.imdecode(np.fromfile(image, np.uint8), cv2.IMREAD_COLOR)[:, :, ::-1].astype(np.float32) / 255
        pixels = np.where(pixels <= .04045, pixels / 12.92, ((pixels + .055) / 1.055)**2.4)
    height, width = pixels.shape[:2]
    if width != height * 2 or not 1024 <= width <= 8192 or not np.isfinite(pixels).all():
        raise ValueError("要求 1K 至 8K、宽高比 2:1 的有限值全景")
    if np.max(np.abs(pixels)) > 65504 or np.max(pixels) <= 0:
        raise ValueError("全景无光或超出半精度范围")
    thumb = cv2.resize(pixels, (1024, 512), interpolation=cv2.INTER_AREA)
    preview.parent.mkdir(exist_ok=True)
    header = {"compression": OpenEXR.DWAB_COMPRESSION, "dwaCompressionLevel": 65.}
    OpenEXR.File(header, {"RGB": np.ascontiguousarray(thumb, np.float16)}).write(str(preview))
    rgb = OpenEXR.File(str(preview)).channels()["RGB"].pixels
    item.update(width=width, bytes=size, sha256=fingerprint(image), previewSha256=fingerprint(preview),
                sphereSha256=save_sphere(rgb, preview.with_suffix(".png")), diffuse=project(rgb))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=ROOT, help="包含 catalog.json 的环境库目录")
    parser.add_argument("--refresh", metavar="ID", help="仅重建指定条目，默认只读核对")
    args = parser.parse_args()
    path = args.root / "catalog.json"
    doc = json.loads(path.read_bytes())
    if args.refresh:
        matches = [item for item in doc["worlds"] if item["id"] == args.refresh]
        if len(matches) != 1:
            parser.error("清单内应有且仅有一个匹配的环境编号")
        refresh(args.root, matches[0])
    verify(args.root, doc)
    if args.refresh:
        path.write_text(json.dumps(doc, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
