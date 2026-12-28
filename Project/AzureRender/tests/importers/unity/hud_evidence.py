"""Compare genuine HUD and world captures. A visual decision still requires the source image."""
from __future__ import annotations

import argparse
from hashlib import sha256
from html.parser import HTMLParser
import json
from pathlib import Path
import re

import numpy as np
from PIL import Image, ImageFont


def undrawn_canvas(source: bytes) -> bytes:
    """Derive a test-only RML control with working buttons but no painted sprites.

    Only the Unity emitter's flat set of tags and double-quoted styles are supported.
    Hiding the root alone would also remove the click targets from hit testing.
    """
    def mask(match):
        tag = match.group()
        prefix = b"opacity:0;"
        if tag.startswith(b"<img "):
            prefix += b"display:none;"
        if b' style="' not in tag:
            return tag.replace(b" ", b' style="' + prefix + b'" ', 1)

        def reset(style):
            rules = re.sub(rb"(^|;)\s*opacity\s*:[^;]*", rb"\1", style[1])
            return b' style="' + prefix + rules.lstrip(b";") + b'"'

        return re.sub(rb' style="([^"]*)"', reset, tag, count=1)

    result = re.sub(rb"<(?:button|div|span|textarea|input|img) [^>]*>", mask, source)
    if (not source.startswith(b"<rml>") or result == source
            or result.count(b"opacity:0;display:none;") != source.count(b"<img ")):
        raise ValueError("Expected a Unity RML capture with explicit image elements")
    return result


def _sum(mask, height, width):
    table = np.pad(mask, ((1, 0), (1, 0))).cumsum(0, dtype=np.int32).cumsum(1, dtype=np.int32)
    return table[height:, width:] + table[:-height, :-width] - table[height:, :-width] - table[:-height, width:]


def _flat_dark(rgb, size=8):
    """Union of all exact, dark squares. Separate glyph strokes from opaque fills."""
    vertical = (rgb[1:] != rgb[:-1]).any(2)
    horizontal = (rgb[:, 1:] != rgb[:, :-1]).any(2)
    same = (_sum(vertical, size-1, size) == 0) & (_sum(horizontal, size, size-1) == 0)
    dark = rgb[:same.shape[0], :same.shape[1]].max(2) <= 24
    return _sum(np.pad(same & dark, size-1), size, size) != 0


def _black_matte(rgb, world, flat, matte):
    """Test a full-width, bottom-aligned black sprite against its linear-light composite."""
    if matte.ndim != 3 or matte.shape[2] != 4 or matte.dtype != np.uint8 or min(matte.shape[:2]) < 1:
        raise ValueError("Expected an RGBA8 bottom sprite")
    h, w = rgb.shape[:2]
    sh, sw = matte.shape[:2]
    y, x = np.nonzero(flat)
    u = (x+.5)*sw/w-.5
    v = (y-h+.5)*sw/w+sh-.5
    inside = v >= -.5
    y, x = y[inside], x[inside]
    u, v = u[inside].clip(0, sw-1), v[inside].clip(0, sh-1)
    ix, iy = u.astype(int), v.astype(int)
    dx, dy = u-ix, v-iy
    alpha = np.zeros(len(u))
    eligible = np.ones(len(u), dtype=bool)
    for sx, wx in ((ix, 1-dx), ((ix+1).clip(max=sw-1), dx)):
        for sy, wy in ((iy, 1-dy), ((iy+1).clip(max=sh-1), dy)):
            rgba = matte[sy, sx]
            weight = wx*wy
            eligible &= (weight == 0) | ((rgba[:, :3] == 0).all(1) & (rgba[:, 3] < 255))
            alpha += rgba[:, 3] * weight
    # GPU: sRGB decode -> multiply the destination by (1 - alpha) -> sRGB encode.
    base = world[y, x]/255.
    base = np.where(base <= .04045, base/12.92, ((base+.055)/1.055)**2.4)
    light = base * (1 - alpha[:, None]/255.)
    predicted = np.where(light <= .0031308, light*12.92, light**(1/2.4)*1.055-.055)
    error = np.abs(predicted*255 - rgb[y, x]).max(1)
    matched = eligible & (alpha > 0) & (error <= 1)
    return {"matchedPixels": int(matched.sum()),
            "maxChannelError": round(float(error[matched].max(initial=0)), 5),
            "opaqueTexels": int((matte[:, :, 3] == 255).sum()),
            "maxAlpha": int(matte[:, :, 3].max()),
            "sampleAlpha": sorted(set(np.rint(alpha[matched]).astype(int).tolist()))}


def compare(rgb, world, target=(0, 0, 0), bottom=None):
    """Compute the changed footprint against the same camera, pose and lighting."""
    if (rgb.shape != world.shape or rgb.ndim != 3 or rgb.shape[2] != 3 or min(rgb.shape[:2]) < 8
            or rgb.dtype != np.uint8 or world.dtype != np.uint8):
        raise ValueError("Expected matching RGB8 captures of at least 8 by 8 pixels")
    h, w = rgb.shape[:2]
    unchanged = np.abs(rgb.astype(np.int16) - world).max(2) <= 1
    center = unchanged[int(.25*h):int(.8*h), int(.2*w):int(.72*w)]
    exact = (rgb == target).all(2)
    painted = exact & ~unchanged
    flat = _flat_dark(rgb) & ~unchanged
    composite = _black_matte(rgb, world, flat, bottom) if bottom is not None else None
    target_fade = _black_matte(rgb, world, painted, bottom) if bottom is not None else None
    residual = int(flat.sum()) - (composite["matchedPixels"] if composite else 0)

    def percent(mask):
        return round(float(mask.mean()) * 100, 5)

    return {"width": w, "height": h, "target": list(target), "targetPixels": int(exact.sum()),
            "targetPct": percent(exact), "targetOverlayPixels": int(painted.sum()),
            "targetComposite": target_fade, "exactBackgroundPixels": int((rgb == world).all(2).sum()),
            "darkPct": percent(rgb.max(2) <= 16),
            "flatDarkOverlayPixels": int(flat.sum()), "flatDarkOverlayPct": percent(flat),
            "bottomComposite": composite, "unexplainedFlatDarkPixels": residual,
            "unexplainedFlatDarkPct": round(100 * residual / flat.size, 5),
            "unchangedPixels": int(unchanged.sum()), "unchangedPct": percent(unchanged),
            "centerUnchangedPct": percent(center)}


class _Text(HTMLParser):
    def __init__(self):
        super().__init__()
        self.values = []

    def handle_data(self, data):
        self.values.append(data)

    def handle_starttag(self, tag, attrs):
        for name, value in attrs:
            if value and (name in ("title", "alt", "placeholder")
                          or (name == "value" and tag in ("button", "input", "textarea"))):
                self.values.append(value)


def text_audit(documents, view, font):
    reader = _Text()
    for path in documents:
        reader.feed(path.read_text(encoding="utf-8-sig"))
        reader.close()

    def translations(value):
        # Include text reached only after an action, even in nested collections.
        if isinstance(value, dict):
            for key, child in value.items():
                if key in ("ja", "en", "zh-Hans", "zh-Hant", "pt-BR", "ko", "ru") and isinstance(child, str):
                    reader.values.append(child)
                else:
                    translations(child)
        if isinstance(value, list):
            for item in value:
                translations(item)

    translations(view)
    for track in view.get("music", {}).get("tracks", []):
        reader.values.extend([track["title"], track["artist"]])
    glyphs = {c for text in reader.values for c in text if not c.isspace()}
    face = ImageFont.truetype(str(font), 32)
    missing = bytes(face.getmask(chr(0x10ffff)))
    absent = [f"U+{ord(c):04X}" for c in sorted(glyphs)
              if c in "\ufffd\u25a1" or bytes(face.getmask(c)) == missing]
    return {"font": face.getname()[0], "distinctGlyphs": len(glyphs), "missingGlyphs": absent,
            "rawKeys": sorted(set(re.findall(r"(?<![a-zA-Z0-9_])ui_[a-zA-Z0-9_]+", "\n".join(reader.values)))),
            "formatTags": sorted(set(re.findall(r"</?size[^>]*>", "\n".join(reader.values))))}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("hud", type=Path)
    parser.add_argument("world", type=Path)
    parser.add_argument("--target", type=int, nargs=3, default=(0, 0, 0))
    parser.add_argument("--package", type=Path)
    parser.add_argument("--font", type=Path)
    parser.add_argument("--bottom", type=Path, help="Full-width, bottom-aligned black fade (PNG)")
    args = parser.parse_args()
    matte = None
    if args.bottom:
        with Image.open(args.bottom) as sprite:
            matte = np.asarray(sprite.convert("RGBA"))
    with Image.open(args.hud) as frame, Image.open(args.world) as world:
        metrics = compare(np.asarray(frame.convert("RGB")), np.asarray(world.convert("RGB")), args.target, matte)
    if matte is not None:
        metrics["bottomComposite"].update(name=args.bottom.name, sha256=sha256(args.bottom.read_bytes()).hexdigest())
    metrics["sha256"] = {key: sha256(path.read_bytes()).hexdigest()
                         for key, path in (("hud", args.hud), ("world", args.world))}
    if args.package:
        if not args.font:
            parser.error("Pass the actual fallback font path with --font")
        assets = (args.package / "assets").resolve()

        def local(uri):
            path = (assets / uri.removeprefix("assets:/")).resolve(strict=True)
            if not uri.startswith("assets:/") or path.parent != assets:
                raise ValueError("Expected a local UI file")
            return path

        report = json.loads((args.package / "unity-import.json").read_bytes())
        mount, = report["uiMounts"]
        view = json.loads(local(mount["table"]).read_bytes())["value"]
        metrics["text"] = text_audit([local(doc["rml"]) for doc in report["uiDocuments"]], view, args.font)
        metrics["text"]["missingBindings"] = sorted({key for doc in report["uiDocuments"]
            for key in doc.get("localization", {}).get("missing", [])})
    print(json.dumps(metrics, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
