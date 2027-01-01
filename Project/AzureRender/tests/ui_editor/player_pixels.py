"""Compare independent Player screenshots with saved design-space rectangles."""
import hashlib
import json
import math
import time

from PIL import Image
import numpy as np

from fixtures.player_session import playing


def load(path):
    with Image.open(path) as image:
        assert image.size == (1280, 720), image.size
        return np.asarray(image.convert("RGB"), dtype=np.int16)


def pixel_bounds(frame, key):
    # RmlUi Math::SnapToPixelGrid rounds both edges with floor(value + 0.5).
    # Python round() would move a half-pixel edge to the nearest even integer.
    x, y, w, h = next(n["bounds"] for n in frame["nodes"] if n["id"] == key)
    left, top, right, bottom = (math.floor(v + 0.5) for v in (x, y, x + w, y + h))
    return [left, top, right - left, bottom - top]


def verify_boxes(image, frame, colors):
    """Search the entire Player frame. Do not restrict masks to the expected area."""
    receipt = {}
    for key, codes in colors.items():
        expected = pixel_bounds(frame, key)
        mask = np.zeros(image.shape[:2], dtype=bool)
        for color in codes.split():
            rgb = list(bytes.fromhex(color))
            mask |= (np.abs(image - rgb) <= 1).all(axis=2)
        ys, xs = np.nonzero(mask)
        assert len(xs), (key, codes, image[expected[1] + 2, expected[0] + 2].tolist())
        actual = [int(xs.min()), int(ys.min()), int(xs.max() - xs.min() + 1), int(ys.max() - ys.min() + 1)]
        assert expected == actual, (key, expected, actual)
        receipt[key] = dict(editor=expected, player=actual, pixels=len(xs))
    return receipt


def glyphs(image, frame, key):
    x, y, w, h = pixel_bounds(frame, key)
    return (image[y:y+h, x:x+w] > 205).all(axis=2)


def run_player(binary, project, output, frame, *, novel):
    profile, api = output / "profile", []
    with playing(binary, project, binary.parent, profile, output / "player",
                 on_ready=lambda _, call: api.append(call), expected_audio_starts=0,
                 player_args=("--game-ui-scale", "1"), startup_timeout=65) as (click, _, _, snap):
        call = api[0]
        path = snap("loaded.png")
        first = load(path)
        report = dict(image=path.name, sha256=hashlib.sha256(path.read_bytes()).hexdigest())
        if not novel:
            report["boxes"] = verify_boxes(first, frame, {
                "health": "fe4163 541d38", "fill": "fe4163", "inspect": "3851c5",
                "popup": "302553", "accept": "694298"})
            assert glyphs(first, frame, "inspect").sum() > 75
            click("inspect")
            click("accept")
            return report

        layers = json.loads(call("query", name="render.layered2d"))
        assert layers["active"] and layers["source"] == "runtime", layers
        report["boxes"] = verify_boxes(first, frame, {
            "dialog": "39214f", "slots": "302553", "vn-save": "ba5039",
            "vn-load": "794c9b", "vn-next": "3659ae"})
        assert glyphs(first, frame, "line").sum() > 70 and glyphs(first, frame, "vn-save").sum() > 55
        call("wait-frames", frames=30)
        click("vn-next")
        second = load(snap("second.png"))
        changed = int(np.count_nonzero(glyphs(first, frame, "line") != glyphs(second, frame, "line")))
        assert changed > 100, changed
        click("vn-save")
        limit = time.monotonic() + 5
        while not list(profile.glob("project-*/save-narrative2-*.json")):
            assert time.monotonic() < limit, "No narrative save"
            call("wait-frames", frames=4)
        slot, = profile.glob("project-*/save-narrative2-*.json")
        data = json.loads(slot.read_bytes())["payload"]
        assert data["scope"] == dict(director="director", program="dialogue", slot="manual"), data["scope"]
        saved, = data["checkpoint"]["story"]["frames"]
        assert saved["position"]["node"] == "second", saved
        call("wait-frames", frames=30)
        click("vn-next")
        assert not glyphs(load(snap("ended.png")), frame, "line").any()
        click("vn-load")
        restored = load(snap("restored.png"))
        assert np.array_equal(glyphs(restored, frame, "line"), glyphs(second, frame, "line"))
        report.update(changedGlyphPixels=changed, saved=data["scope"], restored=saved["position"]["node"])
        return report
