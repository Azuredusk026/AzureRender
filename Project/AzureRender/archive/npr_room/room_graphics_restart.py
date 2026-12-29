"""Derive an isolated player restart configuration from a committed graphics slot."""

import json
import math
from pathlib import Path
import re
import stat

from .room_graphics_options import DESKTOP_TIER, LABELS, checked_initial_tier
from .room_graphics_probe import ENGINE, sha
from .room_graphics_sampling import save_json
from .room_graphics_store import snapshot
from .room_parity_audit import checked, load, require
from .room_ui_project import replace_once


PATCH = "0f9dec3753ee303ee18808ae4edd0e09d35c73f600aa8557fbe7ce625a2ba263"
QUALITY = ("画質・再起動後", "Quality on restart", "画质（重启生效）", "畫質（重啟生效）",
           "Qualidade ao reiniciar", "재시작 후 화질", "Качество при запуске")
AA = "render.antiAliasing"
SAMPLES = "render.msaaSamples"
STENCIL = "render.multisampleStencil"
SHADOW = "render.mainLightShadowQuality"
SCALE = "render.scalePercent"
TIER = "render.qualityTier"
UPSCALING = "render.spatialUpscaling"


def label_restart(controller):
    def translations(values):
        return "quality={" + ",".join(json.dumps(s, ensure_ascii=False) for s in values) + "}"
    return replace_once(controller, translations(LABELS["quality"]), translations(QUALITY))


def unique_pairs(pairs):
    result = dict(pairs)
    require(len(result) == len(pairs), "Duplicate key")
    return result


def strict_json(raw):
    def invalid(value):
        raise ValueError("Invalid JSON number")

    def finite(value):
        number = float(value)
        require(math.isfinite(number), "Non-finite JSON number")
        return number

    return json.loads(raw.decode("utf8"), object_pairs_hook=unique_pairs, parse_constant=invalid, parse_float=finite)


def document(raw):
    result = strict_json(raw)
    require(type(result) is dict and type(result.get("schemaVersion")) is int
            and result["schemaVersion"] == 1, "Unknown schema")
    return result


def payload(raw):
    data = document(raw)
    saved = data.get("payload")
    require(len(data) == 2 and type(saved) is list and len(saved) == 3 and all(type(i) is int for i in saved)
            and saved[0] == 1 and 0 <= saved[1] <= 2 and 35 <= saved[2] <= 100, "Invalid graphics payload")
    return saved


def settings(base, slot):
    config = document(base)
    values = config.get("values")
    require(len(config) == 2 and type(values) is dict and
            all(k.startswith(("render.", "runtime.", "input.")) for k in values), "Invalid project settings")
    for key, allowed in ((AA, range(5)), (SAMPLES, (2, 4)), (SHADOW, range(3)), (SCALE, range(35, 101)),
                         (TIER, range(-1, 3))):
        if key in values:
            require(type(values[key]) is int and values[key] in allowed, f"Invalid project setting: {key}")
    for key in (STENCIL, UPSCALING):
        require(key not in values or type(values[key]) is bool, f"Invalid project setting: {key}")
    if TIER in values:
        return config, "authored"
    if slot is None:
        return config, "absent"
    try:
        _, quality, _ = payload(slot)
    except (UnicodeError, ValueError, RecursionError):
        return config, "invalid"
    return _apply_quality(config, quality)


def _apply_quality(config, quality):
    values = config["values"]
    authored_count = len(values)
    mode = values.setdefault(AA, 1 if quality == 0 else 4)
    if mode == 4 and quality:
        values.setdefault(SAMPLES, 1 << quality)
        values.setdefault(STENCIL, True)
    values.setdefault(SHADOW, quality)
    return config, "authored" if len(values) == authored_count else "saved"


def guarded_read(path, maximum, *, missing=None):
    if not path.exists():
        require(path.resolve() == path and not path.is_symlink(), "Redirected input")
        return missing
    info = path.stat()
    require(path.resolve(strict=True) == path and path.is_file() and info.st_nlink == 1, "Shared input")
    with path.open("rb") as stream:
        raw = stream.read(maximum + 1)
    require(len(raw) <= maximum, "Oversized input")
    return raw


def restart_layer(project, profile):
    """Read the committed destination only. A missing/invalid slot preserves authored settings."""
    require(project.parent == profile.parent and project.name == "p" and profile.name == "save"
            and project.parent.name == "room" and "-room-c48-" in project.parent.parent.name
            and project.parent.parent.parent == ENGINE / "build/runs", "Expected detached Room")
    entry = guarded_read(project / "project.azureproject", 2 * 1024**2)
    token = document(entry).get("id")
    require(type(token) is str and re.fullmatch(r"c48-[0-9a-f]{32}", token), "Expected test project ID")
    base = guarded_read(project / "config/engine-settings.json", 2 * 1024**2,
                        missing=b'{"schemaVersion":1,"values":{}}')
    target = profile / ("project-" + token.encode().hex()) / "save-room-graphics-options.json"
    return settings(base, guarded_read(target, 4096))


def factory_settings(base, slot):
    """Use Room's high startup preset for a missing or invalid slot. Scale stays on the window."""
    config, status = settings(base, slot)
    if status in ("absent", "invalid"):
        _apply_quality(config, 2)
        return config, "factory-" + status
    return config, status


def tier_settings(base, slot, *, initial_tier=DESKTOP_TIER):
    """Select an engine preset without materializing its individual defaults.

    The project can pin a tier (including -1) and any individual setting.
    The window controller owns scale. An invalid slot is never rewritten.
    """
    initial_tier = checked_initial_tier(initial_tier)
    config, _ = settings(base, None)
    values = config["values"]
    if TIER in values:
        return config, "authored"
    tier, reason = initial_tier, "factory-absent"
    if slot is not None:
        try:
            _, tier, _ = payload(slot)
            reason = "saved"
        except (UnicodeError, ValueError, RecursionError):
            reason = "factory-invalid"
    values[TIER] = tier
    return config, reason


def tier_restart_layer(project, profile, *, initial_tier=DESKTOP_TIER):
    """Read a specific project and committed profile. Never resolve a user default."""
    require(project.is_absolute() and profile.is_absolute() and project.resolve(strict=True) == project
            and project.is_dir() and profile.resolve() == profile
            and (not profile.exists() or profile.is_dir()), "Expected explicit local project and profile")
    entry = guarded_read(project / "project.azureproject", 2 * 1024**2)
    require(entry is not None, "Missing project")
    token = document(entry).get("id")
    require(type(token) is str and 0 < len(token.encode("utf8")) <= 100, "Invalid save project identity")
    base = guarded_read(project / "config/engine-settings.json", 2 * 1024**2,
                        missing=b'{"schemaVersion":1,"values":{}}')
    target = profile / ("project-" + token.encode("utf8").hex()) / "save-room-graphics-options.json"
    return tier_settings(base, guarded_read(target, 4096), initial_tier=initial_tier)


def factory_restart_layer(project, profile):
    """Read only the committed private slot. Never create a save or consult a default profile."""
    root = project.parent
    require(root.name == "room" and project == root / "p" and profile == root / "save"
            and root.parent.parent == ENGINE / "build/runs" and "-room-c416-" in root.parent.name
            and root.resolve(strict=True) == root and profile.resolve() == profile,
            "Expected isolated factory Room")
    entry = guarded_read(project / "project.azureproject", 2 * 1024**2)
    token = document(entry).get("id")
    require(type(token) is str and re.fullmatch(r"c416-[0-9a-f]{32}", token), "Expected factory test ID")
    base = guarded_read(project / "config/engine-settings.json", 2 * 1024**2,
                        missing=b'{"schemaVersion":1,"values":{}}')
    target = profile / ("project-" + token.encode().hex()) / "save-room-graphics-options.json"
    return factory_settings(base, guarded_read(target, 4096))


def matrix_case(quality, percent):
    require(type(quality) is int and quality in (0, 1, 2) and type(percent) is int
            and percent in (35, 50, 75, 100), "Unknown matrix input")
    slot = dict(schemaVersion=1, payload=[1, quality, percent])
    config, status = settings(b'{"schemaVersion":1,"values":{}}', json.dumps(slot).encode())
    require(status == "saved", "Matrix input rejected")
    size = (0, 2048, 4096)[quality]
    shadow = dict(quality=quality, enabled=bool(size), atlasSize=size, storageSize=size or 16, tileSize=size // 2,
                  configuredCascades=1 << quality, activeCascades=(1 << quality) if size else 0)
    return dict(name=f"q{quality}-s{percent}", slot=slot, config=config, samples=1 << quality,
                shadow=shadow, scene=[1280 * percent // 100, 720 * percent // 100], output=[1280, 720],
                upscaler="native" if percent == 100 else "fsr1-easu-rcas")


CONTROL_KEYS = {"shadow-off": SHADOW, "msaa-off": AA, "linear": UPSCALING}


def control_case(name):
    """Use the same high-quality slot and change one startup setting only."""
    require(name in CONTROL_KEYS, "Unknown control")
    percent = 50 if name == "linear" else 100
    case = matrix_case(2, percent)
    case.update(name=name, reference=case["name"])
    case["config"]["values"][CONTROL_KEYS[name]] = False if name == "linear" else 0
    if name == "shadow-off":
        case["shadow"] = matrix_case(0, percent)["shadow"]
    elif name == "msaa-off":
        case["samples"] = 1
    else:
        case["upscaler"] = "linear"
    return case


def validate_observations(case, capture, runtime, before, after, *, panel=True):
    require(isinstance(runtime, dict) and isinstance(capture, dict), "Missing recording reports")
    for report, names in (
        (runtime, ("activeScripts", "uiDrawCalls", "replayedActions", "replayDelayedFrames")),
        (capture, ("width", "height", "sceneRenderWidth", "sceneRenderHeight", "capturedFrames", "renderedFrames",
                   "sceneDisplayMaskImages", "sceneDisplayMaskBytes", "antiAliasing", "requestedRasterizationSamples",
                   "rasterizationSamples", "multisampleSourceSlots", "multisampleBytes", "multisampleAllocatedBytes")),
    ):
        require(all(type(report.get(k)) is int and report[k] >= 0 for k in names), "Invalid numeric report field")
        require("sceneUpscaler" not in report or report["sceneUpscaler"] == case["upscaler"],
                "Conflicting upscaling path")
    require("sceneUpscaling" not in capture or capture["sceneUpscaling"] == runtime.get("sceneUpscaling"),
            "Conflicting upscaling reports")
    require(before == after and before["data"] == case["slot"], "Restart changed saved settings")
    require(runtime.get("renderer") == "character" and runtime["activeScripts"] == 8
            and runtime.get("scriptErrors") == [] and runtime.get("presentationErrors") == []
            and (not panel or runtime["uiDrawCalls"] > 0) and runtime["replayedActions"] == 2
            and not runtime["replayDelayedFrames"], "Room replay mismatch")
    shadow = runtime.get("mainLightShadow")
    require(isinstance(shadow, dict) and all(type(shadow.get(k)) is type(v) and shadow[k] == v
                                             for k, v in case["shadow"].items()),
            "Main-light shadow mismatch")
    require([capture["width"], capture["height"]] == case["output"]
            and [capture["sceneRenderWidth"], capture["sceneRenderHeight"]] == case["scene"]
            and capture["capturedFrames"] == capture["renderedFrames"] == 9, "Frame dimensions or count mismatch")
    pixels = case["scene"][0] * case["scene"][1]
    require(capture["sceneDisplayMaskImages"] == 2 and capture["sceneDisplayMaskBytes"] == 2 * pixels
            and capture.get("sceneDisplayMaskFormat") == "R8_UNORM", "Display mask mismatch")
    count = case["samples"]
    require(capture["antiAliasing"] == case["config"]["values"][AA]
            and capture.get("multisampleRequested") is (count > 1)
            and capture["requestedRasterizationSamples"] == capture["rasterizationSamples"] == count
            and capture.get("multisampleFallback") == "", "Unexpected sample count or fallback")
    formats = capture.get("sceneAttachmentFormats")
    require(type(formats) is list and len(formats) == 3 and all(type(v) is int for v in formats), "Invalid formats")
    color, depth, normal = formats
    require((color, normal) == (97, 37) and depth in (129, 130), "Missing HDR, normal or depth-stencil attachment")
    slots = 2 if count > 1 else 0
    expected = pixels * slots * count * (21 if depth == 130 else 17)
    require(capture["multisampleSourceSlots"] == slots and capture["multisampleBytes"] == expected
            and expected <= capture["multisampleAllocatedBytes"] <= 512 * 1024**2, "MSAA source mismatch")
    validate_upscaling(case, runtime.get("sceneUpscaling"), capture["renderedFrames"])


def validate_upscaling(case, observation, frames, previous=None):
    """Validate the last submitted main view and its independent pass counters."""
    require(isinstance(observation, dict), "Missing sceneUpscaling runtime report")
    require(type(frames) is int and frames > 0, "No submitted frames")
    counters = ("submission", "submittedFrames", "easuFrames", "rcasFrames")
    if previous is None:
        previous = dict.fromkeys(counters, 0)
    require(isinstance(previous, dict) and all(type(previous.get(k)) is int and previous[k] >= 0 for k in counters)
            and previous["easuFrames"] == previous["rcasFrames"] <= previous["submittedFrames"],
            "Invalid initial upscaling counters")
    percent = case["slot"]["payload"][2]
    linear = case["name"] == "linear"
    if linear:
        require(case == control_case("linear") and case["config"]["values"][CONTROL_KEYS["linear"]] is False,
                "Unverified linear override")
    active = percent < 100 and not linear
    require(case["upscaler"] == ("linear" if linear else "fsr1-easu-rcas" if active else "native"),
            "Unexpected upscaling policy")
    expected = dict(path=case["upscaler"], enabled=active, spatialEnabled=True, scalePercent=percent,
                    easuExecuted=active, rcasExecuted=active, submittedFrames=previous["submittedFrames"] + frames,
                    fallbackReason=None if active else "no-upscaler" if linear else "native-resolution")
    for name, size in (("render", case["scene"]), ("input", case["scene"]), ("output", case["output"])):
        expected[name + "Width"], expected[name + "Height"] = size
    for key, value in expected.items():
        require(key in observation and type(observation[key]) is type(value) and observation[key] == value,
                "Unexpected sceneUpscaling field: " + key)
    for key in ("submission", "easuFrames", "rcasFrames"):
        require(type(observation.get(key)) is int, "Missing upscaling counter: " + key)
    count = observation["easuFrames"] - previous["easuFrames"]
    # A saved scale may take effect after the initial native submissions.
    require(observation["submission"] > previous["submission"]
            and count == observation["rcasFrames"] - previous["rcasFrames"]
            and (0 < count <= frames if active else count == 0), "Unpaired or missing FSR passes")
    stops = observation.get("sharpnessStops")
    require("sharpnessStops" in observation and
            (type(stops) is float and abs(stops - .2) < 1e-5 if active else stops is None),
            "Unexpected RCAS sharpness")
    return count


def slider_position(rgb, percent, visible, *, fade_background=None):
    """Check the 720p graphics page against the rendered slider and track together."""
    import numpy as np
    require(rgb.shape == (720, 1280, 3) and rgb.dtype == np.uint8, "Unexpected frame")
    region = rgb[276:293, 586:802].astype(np.int16)
    r, g, b = region.transpose(2, 0, 1)
    cyan = (g - r > 40) & (b - r > 40) & (abs(g - b) < 25) & (g >= 150) & (b >= 155)
    track = (abs(g - r) <= 12) & (b - r >= 15) & (b - r <= 44) & (r >= 62) & (b <= 135)
    if fade_background is not None:
        require(visible and fade_background.shape == rgb.shape and fade_background.dtype == rgb.dtype,
                "Unexpected slider background")
        # Frame 7 is translucent. Fit on the paired 50% and 100% views in linear light.
        background = fade_background[276:293, 586:802].astype(float)
        predicted = (np.array([68., 65., 97.]) ** 2.2 + .137 * background ** 2.2) ** (1 / 2.2)
        track = np.max(np.abs(region - predicted), axis=2) <= 8
    if not visible:
        require(track.mean() < .5 and not np.any(cyan.sum(axis=0) >= 10)
                and not np.any(cyan.sum(axis=1) >= 10), "Unexpected slider or track")
        return None
    columns = np.flatnonzero(cyan[8])
    require(15 <= len(columns) <= 19 and columns[-1] - columns[0] + 1 == len(columns),
            "Missing or split slider")
    left, right = columns[0], columns[-1]
    center = 586 + float(left + right) / 2
    require(abs(center - (595 + (percent - 35) * 199 / 65)) <= 2 and
            cyan[:, left:right + 1].all() and cyan.sum() == 17 * len(columns) and
            track[:, :left].sum() + track[:, right + 1:].sum() >= .97 * 17 * (216 - len(columns)),
            "Misplaced, clipped or discolored slider or missing track")
    return center


def room_thumb(image, percent, visible):
    import numpy as np
    from PIL import Image
    background = None
    if visible and image.name == "frame_000006.png" and image.parents[1].name == "panel":
        with Image.open(image.parents[2] / "scene/frames" / image.name) as scene:
            background = np.asarray(scene.convert("RGB"))
    with Image.open(image) as frame:
        return slider_position(np.asarray(frame.convert("RGB")), percent, visible, fade_background=background)


def verify_recording(folder, quality, percent, save, before, *, panel=True, control=None):
    """Read a completed isolated nine-frame recording and its pre-launch save identity."""
    from PIL import Image
    case = matrix_case(quality, percent)
    if control is not None:
        variant = control_case(control)
        require(not panel and variant["reference"] == case["name"], "Wrong control reference")
        case = variant
    manifest = folder / "frames/capture_manifest.json"
    capture = strict_json(manifest.read_bytes())
    runtime = strict_json((folder / "runtime.json").read_bytes())
    after = snapshot(save)
    validate_observations(case, capture, runtime, before, after, panel=panel)
    log = (folder / "player.log").read_bytes()
    require(b"Allocator after unload: buffers=0 images=0" in log and
            not any(key in log for key in (b"VUID-", b"Validation Error", b"[error]", b"[warning][game-ui]")),
            "Runtime diagnostics or unreleased resources")
    frames = sorted((folder / "frames").glob("frame_*.png"))
    require([p.name for p in frames] == [f"frame_{i:06}.png" for i in range(9)], "Incomplete frame set")
    for image in frames:
        with Image.open(image) as frame:
            frame.load()
            require(list(frame.size) == case["output"], "Unexpected decoded dimensions")
    thumb = [room_thumb(p, percent, panel) for p in (frames[6], frames[-1])]
    return dict(case=case["name"], capture=sha(manifest), runtime=sha(folder / "runtime.json"), save=after["sha256"],
                upscaling=runtime["sceneUpscaling"], shadow=runtime["mainLightShadow"],
                samples=capture["rasterizationSamples"],
                **{"panel" if panel else "scene": sha(frames[-1])}, thumbX=thumb, frames=[sha(f) for f in frames])


def prepare_matrix(run, recovery):
    from .room_parity_audit import pipelines
    reference = pipelines(recovery)
    captures = recovery / "Evidence/OriginalGameCapture"
    sources = {"capture-manifest.json": "8e712ff364da9794354ced58a067e8c8506b0c0d6c3b8e58ace893c5b6afd9da",
               "original-graphics-settings.png": "4dd9a185d384c71d8692ec78834a3c25f220c3d0c4ef66c49838f27658de5087",
               "original-day-room-1280.png": "967c78f2d7bfbd0c46e5aa7cf4813d1af8c60870acbc5b0dab17b843b9e4bd94"}
    for name, digest in sources.items():
        checked(captures / name, digest)
    cases = []
    for quality, profile in enumerate(reference.values()):
        original = profile["settings"]
        for percent in (35, 50, 75, 100):
            case = matrix_case(quality, percent)
            target = original["MainLightShadowmapResolution"] if original["MainLightShadowsSupported"] else 0
            require(case["samples"] == original["MSAA"] and case["shadow"]["atlasSize"] == target
                    and case["shadow"]["configuredCascades"] == original["ShadowCascadeCount"], "URP mismatch")
            cases.append(case)
    require(len(cases) == 12, "Incomplete matrix")
    directory = run / "matrix"
    directory.mkdir()
    for case in cases:
        folder = directory / case["name"]
        folder.mkdir()
        save_json(folder / "engine-settings.json", case["config"])
        save_json(folder / "save-room-graphics-options.json", case["slot"])
    save_json(directory / "actions.json", dict(schemaVersion=1, actions=[
        dict(frame=i, action="key", key=290, down=(i == 1)) for i in (1, 2)]))
    save_json(directory / "plan.json", dict(inputs="synthetic", observedCases=0, sources=sources, cases=cases,
              matchedReferenceFrames=0, originalWindow=[856, 511], originalConfigured=[1280, 720]))
    print(directory / "plan.json")


def emit(room_run, run, patch, matrix=None):
    require(run.absolute() == run.resolve(strict=True) and run.parent == ENGINE / "build/runs"
            and "-room-c410-" in run.name and run.stat().st_file_attributes & stat.FILE_ATTRIBUTE_COMPRESSED,
            "Expected compressed restart run")
    budget = load(run / "budget.json")
    require(budget["allowed"] and 0 < budget["plannedBytes"] <= 4 * 1024**2, "Expected bounded run")
    require(patch.parent.parent == ENGINE / "build/runs" and "-room-c49-" in patch.parent.name,
            "Expected isolated sampling candidate")
    checked(patch, PATCH)
    receipt = room_run / "room/resume/verified.json"
    checked(receipt, "56cdd598f41e8aeab4e874299ff695e9b798f6f619b30558b3d6d548e5dbecbe")
    verified = load(receipt)
    index = room_run / "room/inputs.json"
    checked(index, verified["preparation"]["inputs"])
    project, profile = room_run / "room/p", room_run / "room/save"
    for name in ("project.azureproject", "assets/display.lua"):
        checked(project / name, load(index)[name])
    slot = profile / ("project-" + verified["project"].encode().hex()) / "save-room-graphics-options.json"
    require(snapshot(slot) == verified["after"], "Unexpected committed slot")
    config, result = restart_layer(project, profile)
    require(result == "saved" and config["values"] == {AA: 4, SAMPLES: 4, STENCIL: True, SHADOW: 2},
            "Unexpected preset")
    text = label_restart((project / "assets/display.lua").read_text(encoding="utf8"))
    if matrix is not None:
        prepare_matrix(run, matrix)
        return
    directory = run / "restart"
    directory.mkdir()
    layer = directory / "engine-settings.json"
    save_json(layer, config)
    controller = directory / "display.lua"
    with controller.open("x", encoding="utf8", newline="\n") as stream:
        stream.write(text)
    require(snapshot(slot) == verified["after"], "Source save changed")
    for name in ("project.azureproject", "assets/display.lua"):
        checked(project / name, load(index)[name])
    save_json(directory / "receipt.json", dict(source=7929, saved=verified["after"]["sha256"], candidate=PATCH,
              settings=sha(layer), controller=sha(controller), values=config["values"], scaleSource="azure.scene-sampling",
              restart=True, playerLaunched=False, actualSamples=None, renderedLabelVerified=False))
    print(directory / "receipt.json")


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--matrix", type=Path, metavar="RECOVERY", help="Prepare the 12 combined test inputs")
    for name in ("room", "run", "patch"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    emit(args.room.absolute(), args.run.absolute(), args.patch.absolute(), args.matrix)
