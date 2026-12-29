"""Compare registered room lighting and isolated sampling controls in image space."""

import argparse
import json
from copy import deepcopy
from pathlib import Path

import numpy as np
from PIL import Image

from .room_graphics_live import REGIONS as ROOM_REGIONS
from .room_graphics_live import checked, load, region_metrics, require, save_json, sha


PUBLICATION = "bbd51ab70f741cefb098d91e344823f08350b6920065bf0e0974f8200e989ad9"
SUMMARY = "e6f63bb216ffccb349d6ed45012d67389396a0175ff238ff9ef352a18dc5218e"
FIXTURE = "assets/source-fixtures/301dc59484ab5f44a340116f9b01486d.gltf"
FIXTURE_SHA = "b12331f51a3ac2e4c8343959b27559c0003086c184d20bb06c003f8a5bbdbc2c"
FIXTURE_NODE = "source-fixture-" + Path(FIXTURE).stem
CAPTURED = {"Cloudy": "7f9e88721b04f415ce6c04f7ca6e565f733eb24379be81750d1170fdac8070b4",
            "Night": "7ace9f1935ade2509704894b2f5430f22ba6eb435d8d07c0205b04b8cf3d1118"}
REGIONS = dict(leftLamp=(105, 170, 214, 230), bulb=(153, 204, 171, 213), rim=(142, 217, 177, 225),
               rightLamp=(1155, 206, 1259, 303), books=(153, 347, 267, 496), cup=(143, 502, 263, 603),
               leftSky=(243, 7, 350, 200), rightSky=(896, 7, 1016, 143), wall=(1100, 480, 1240, 540),
               poster=(1167, 10, 1261, 144))


EMISSION_SHA = "65f5a142ad655ee847052e349a190eaaadf951a19a1dabc1c48f17a69a46c968"
SCALAR_REPORT = "c78c946432b39de14970cf19a6e7e608eca17787cc3da916e248e573683d4ca8"


def source_emission(material):
    require(material["name"] == "mt_komono" and material["shader"] == "lilToon", "Wrong source shader")
    for key, expected in (("_UseEmission", 1), ("_UseEmission2nd", 0), ("_EmissionBlend", 1),
                          ("_EmissionColor", dict.fromkeys("rgba", 1))):
        row, = (r for r in material["colors" if key == "_EmissionColor" else "floats"] if r["name"] == key)
        require(row["value"] == expected and row["propertyBlock"] is False, "Source emission drift")
    binding, = (r for r in material["textures"] if r["name"] == "_EmissionMap")
    require(binding["texture"] == "t_komono_00_emi" and binding["scale"] == dict(x=1, y=1)
            and binding["offset"] == dict(x=0, y=0), "Source texture transform drift")
    return dict(color=[1, 1, 1, 1], blend=1, secondary=False, binding=binding)


def emission_texture(assets, repaired):
    raw = assets / "Texture2D/t_komono_00_emi.png"
    metadata = raw.with_suffix(".png.meta")
    material = assets / "Material/mt_komono.mat"
    checked(raw, EMISSION_SHA)
    checked(metadata, "db174eab424c61ac2b57c0923a3b8ea7eac79f474c304cbae472d798dcf74e8c")
    checked(material, "b85803f9ef4fe2fcdf7029617ccdada8172523eeaffd6b5bb2309fda2ce32df4")
    guid = "guid: 9fe60e0edb618854f8b1d233496f982d"
    info = metadata.read_text(encoding="utf8")
    mapping = material.read_text(encoding="utf8").split("- _EmissionMap:", 1)[1].splitlines()[1]
    require(guid in info and guid in mapping and "sRGBTexture: 1" in info, "Unity import drift")
    fixture = repaired / "room/p" / FIXTURE
    checked(fixture, FIXTURE_SHA)
    doc = load(fixture)
    index = doc["materials"][0]["emissiveTexture"]["index"]
    image = doc["images"][doc["textures"][index]["source"]]["uri"]
    require(image == EMISSION_SHA + ".png", "Wrong mapped image")
    checked(fixture.parent / image, EMISSION_SHA)
    with Image.open(raw) as raster:
        require(raster.mode == "RGBA" and raster.size == (1024, 1024), "Wrong atlas")
        counts = raster.getcolors(1024**2)
    count, color = max((n, c) for n, c in counts if any(c[:3]))
    return dict(image=EMISSION_SHA, metadata=sha(metadata), material=sha(material), sRGB=True,
                nonblack=sum(n for n, c in counts if any(c[:3])), dominant=color[:3], count=count)


def uniform_emitter(rgb, strength, blue, grade, bloom):
    """Uniform texel response only. Excludes surface light, edges, fog and scene compositing."""
    def linear(encoded):
        x = encoded / 255
        return np.where(x <= .04045, x / 12.92, ((x + .055) / 1.055)**2.4)

    def srgb(value):
        return 255 * np.where(value <= .0031308, 12.92 * value, 1.055 * value**(1/2.4) - .055)

    require(grade["toneMappingEnabled"] and not grade["lut"]["asset"] and bloom["enabled"],
            "Unsupported grade")
    mapped = np.floor(srgb(linear(np.asarray(rgb)) * [1, 1, blue]) + .5)
    hdr = linear(mapped) * strength
    glow = np.maximum(hdr - bloom["threshold"], 0) * bloom["strength"]
    x = (hdr + glow) * 2**grade["exposureEv"]
    aces = np.clip(x * (2.51*x + .03) / (x * (2.43*x + .59) + .14), 0, 1)
    tinted = aces * grade["tint"]
    luma = tinted @ [.2126, .7152, .0722]
    balanced = luma + (tinted - luma) * grade["saturation"]
    display = np.clip((balanced - .5) * grade["contrast"] + .5, 0, 1)
    return dict(packed=mapped.tolist(), emission=hdr.tolist(), glow=glow.tolist(),
                aces=aces.tolist(), encoded=srgb(display).tolist())


def lamp_control(source, strength, *, blue=1):
    """Detach the source and vary only the specified emission parameters."""
    require(type(blue) in (float, int) and 0 <= blue <= 1, "Invalid blue factor")
    require(type(strength) in (float, int) and 0 < strength <= 3.6, "Invalid emission strength")
    result = deepcopy(source)
    material, = result["materials"]
    require(material["name"] == "mt_komono" and material["emissiveTexture"]["index"] == 1
            and material["emissiveFactor"] == [1, 1, 1], "Unexpected fixture binding")
    if blue != 1:
        material["emissiveFactor"][2] = blue
    emission = material["extensions"]["KHR_materials_emissive_strength"]
    require(emission == {"emissiveStrength": 1.6}, "Unexpected initial emission strength")
    emission["emissiveStrength"] = strength
    return result


def check_camera(reference, capture):
    p = np.array([reference["position"][k] for k in "xyz"]) * [1, 1, -1]
    x, y, z, w = (reference["rotation"][k] for k in "xyzw")
    target = p + [2*(x*z + w*y), 2*(y*z - w*x), -(1 - 2*(x*x + y*y))]
    up = np.array([2*(x*y - z*w), 1 - 2*(x*x + z*z), -2*(y*z + x*w)])
    projection, lens = reference["projection"], capture["cameraLens"]
    require((capture["width"], capture["height"]) == (reference["width"], reference["height"]) == (1280, 720)
            and projection["m02"] == projection["m12"] == 0 and lens["offsetNdc"] == [0, 0]
            and lens["projection"] == "perspective" and capture["viewFogMatch"] == "matched", "Camera mismatch")
    errors = [abs(p - capture["qaCameraPosition"]).max(), abs(target - capture["qaCameraTarget"]).max(),
              abs(up - capture["cameraUp"]).max(), abs(2*np.arctan(1/projection["m11"]) - lens["verticalFovRadians"]),
              abs(reference["near"] - lens["nearPlane"]), abs(reference["far"] - lens["farPlane"]),
              abs(projection["m11"]/projection["m00"] - 1280/720)]
    require(np.isfinite(errors).all() and max(errors) < 1e-5, "Camera drift")
    return list(map(float, errors))


def pixels(path, digest):
    checked(path, digest)
    with Image.open(path) as raster:
        require(raster.size == (1280, 720), "Unexpected dimensions")
        return np.asarray(raster.convert("RGB"))


def regions(reference, sample):
    require(reference.shape == sample.shape == (720, 1280, 3)
            and reference.dtype == sample.dtype == np.uint8, "Expected two 720p RGB frames")
    return {key: region_metrics(reference[y:v, x:u], sample[y:v, x:u])
            for key, (x, y, u, v) in REGIONS.items()}


def response(reference, baseline, sample):
    before, after = regions(reference, baseline), regions(reference, sample)
    y, x = np.nonzero((baseline != sample).any(axis=2))
    bounds = [int(x.min()), int(y.min()), int(x.max()+1), int(y.max()+1)] if x.size else None
    unchanged = all(after[key] == before[key] for key in REGIONS if key not in ("leftLamp", "bulb", "rim"))
    better = [key for key in ("leftLamp", "bulb", "rim") if after[key]["rgbMae"] < before[key]["rgbMae"]]
    return dict(before=before, after=after, changedPixels=len(x), changedBounds=bounds,
                otherRegionsUnchanged=unchanged, improved=better,
                lampAndBulbImproved=unchanged and {"leftLamp", "bulb"}.issubset(better))


def references(original, recordings):
    checked(original / "publication.json", PUBLICATION)
    publication = load(original / "publication.json")
    data = {}
    for weather, digest in CAPTURED.items():
        row = publication["frames"][weather + "-00"]
        folder = recordings / "registered" / weather
        checked(folder / "visual.json", digest)
        receipt = load(folder / "visual.json")
        require(row == receipt["sourceAtmosphere"] and receipt["enabledScripts"] == 0
                and receipt["scope"] == "visual-only", "Invalid reference pair")
        metadata = original / "frames" / row["metadata"]
        checked(metadata, row["metadataSHA256"])
        checked(metadata.with_name(metadata.stem + "-depth.f32"), row["depthSHA256"])
        record = load(metadata)
        active = [r for r in record["renderers"] if r["visible"] and r["enabled"]
                  and r["path"].endswith("/m_standlight")]
        require(len(active) == 1 and active[0]["path"].endswith("/m_standlight_mobile (1)/m_standlight"),
                "Unexpected source lamp")
        material = active[0]["materials"][0]
        emission = source_emission(material)
        path = active[0]["path"].rsplit("/", 1)[0] + "/Point Light"
        light, = (item for item in record["lights"] if item["path"] == path and item["enabled"])
        emission["light"] = {k: light[k] for k in ("id", "kind", "color", "intensity", "range", "shadows")}
        source = pixels(metadata.with_suffix(".png"), row["colorSHA256"])
        sample = pixels(folder / "scene/frames/frame_000008.png", receipt["frames"][-1])
        manifest = folder / "scene/frames/capture_manifest.json"
        checked(manifest, receipt["manifest"])
        data[weather] = dict(source=source, record=record, emission=emission, report=dict(frame=row["frame"],
            raw=row["colorSHA256"], quality=None, scalePercent=None, visual=receipt["frames"][-1],
            cameraError=check_camera(record, load(manifest)), regions=regions(source, sample)))
    return data


def audit(original, recordings, repaired, *, include_emission=False):
    refs = references(original, recordings)
    cloud = refs["Cloudy"]
    checked(repaired / "summary.json", SUMMARY)
    summary = load(repaired / "summary.json")
    checked(repaired / "room/p" / FIXTURE, FIXTURE_SHA)
    cases, frames = {}, {}
    for name, row in summary["groups"].items():
        if not name.endswith("/scene"):
            continue
        folder = repaired / row["path"]
        checked(folder / "result.json", row["report"])
        checked(folder / "runtime.json", row["runtime"])
        checked(folder / "frames/capture_manifest.json", row["manifest"])
        result, runtime = load(folder / "result.json"), load(folder / "runtime.json")
        require(row["sync"] and len(runtime["nodes"]) == 616 and runtime["activeScripts"] == 8
                and any(n["id"] == FIXTURE_NODE and n["visible"] for n in runtime["nodes"]), "Wrong project")
        case = result["observation"]["case"]
        require(case not in cases and case == folder.parent.name and row["details"][-1]["byteEqual"], "Mixed cases")
        image = pixels(folder / "frames/frame_000008.png", row["frameSha256"][-1])
        frames[case] = image
        cases[case] = dict(frame=sha(folder / "frames/frame_000008.png"), samples=result["observation"]["samples"],
                           shadow=result["observation"]["shadow"],
                           cameraError=check_camera(cloud["record"], load(folder / "frames/capture_manifest.json")),
                           regions=regions(cloud["source"], image))
    require(len(cases) == 15, "Incomplete scene matrix")
    native = frames["q2-s100"]
    controls = {}
    for key in ("shadow-off", "msaa-off", "linear"):
        base = "q2-s50" if key == "linear" else "q2-s100"
        controls[key] = dict(base=base, regions=regions(frames[base], frames[key]))
    result = dict(summary=SUMMARY, regions=REGIONS, main616Cloudy=cases, controls=controls,
                  visual587={k: v["report"] for k, v in refs.items()})
    if include_emission:
        level = repaired / "room/p/assets/room.azurelevel"
        checked(level, "666ded907fe3ca1fdb76038dda20d3efc9f9bfa98c41ff395a54f519956f6272")
        lamps = load(level)["lights"]
        script = level.with_name("window-time.lua")
        checked(script, "6c87652afcdfcf3029b8a0b8a2a0e411f6a1f435c9a8dcd5cdcfdd45fff02406")
        day = [item for item in lamps if item["id"].startswith("room-phase-day-")]
        selection = '["Day"]={' + ",".join('"' + item["id"] + '"' for item in day) + '}'
        require(len(day) == 2 and selection in script.read_text(encoding="utf8"), "Day light group drift")
        result["sourceBindings"] = {"Day": dict(original=None, projectLights=day,
                                                 level=sha(level), selector=sha(script))}
        for weather, source in refs.items():
            binding = source["emission"]
            key = f'room-phase-{weather.lower()}-unity-light-{binding["light"]["id"]}'
            primary, = (item for item in lamps if item["id"] == key)
            additional = [item for item in lamps if item["id"].startswith(f"room-phase-{weather.lower()}-desk-")]
            result["sourceBindings"][weather] = dict(original=binding, projectLight=primary, deskLights=additional)
    return result, native, cloud["source"]


def control_response(project, repaired, reference, baseline, *, blue=1):
    """Recheck the isolated project and its instrumented 9-frame output."""
    summary = load(repaired / "summary.json")
    checked(repaired / "summary.json", SUMMARY)
    checked(repaired / "room/prepared.json", summary["prepared"])
    checked(repaired / "room/inputs.json", load(repaired / "room/prepared.json")["inputs"])
    old = load(repaired / "room/inputs.json")
    stage, folder = project / "p", project / "scene"
    receipt = load(project / "prepared.json")
    checked(project / "inputs.json", receipt["inputs"])
    inputs = load(project / "inputs.json")
    entry = "project.azureproject"
    require(old.keys() == inputs.keys() and len(inputs) == 3412 and
            {name for name in old if old[name] != inputs[name]} == {entry, FIXTURE}, "Unrelated input change")
    for name, digest in inputs.items():
        path = stage / name
        require(path.resolve(strict=True) == path and path.is_relative_to(stage), "Control input redirection")
        checked(path, digest)
    original = load(repaired / "room/p" / entry)
    detached = load(stage / entry)
    require(original["id"] != detached["id"] == receipt["project"] and
            detached == {**original, "id": detached["id"]}, "Project descriptor drift")
    checked(repaired / "room/p" / FIXTURE, FIXTURE_SHA)
    require(load(stage / FIXTURE) == lamp_control(load(repaired / "room/p" / FIXTURE), 3.6, blue=blue), "Wrong lamp control")
    image = checked_view(project, repaired, "scene")
    return dict(fixture=inputs[FIXTURE], source=FIXTURE_SHA, observation=sha(folder / "result.json"),
                initial=1.6, tested=3.6, **response(reference, baseline, image))


def check_effect(initial, capture, view):
    expected = {"scene": ("beauty", "none", "enabled"), "beauty": ("beauty", "none", "enabled"),
                "dark": ("beauty", "bloom", "disabled"), "grade": ("pre-grade", "none", "enabled")}
    camera = ("none", "current", False) if view == "scene" else ("scene", "scene", True)
    require((capture["qaCamera"], capture["qaLight"], capture["qaHarnessEnabled"]) == camera
            and capture["viewFogMatch"] == initial["viewFogMatch"] == "matched"
            and capture["outlineSettings"] == initial["outlineSettings"], "Diagnostic scene drift")
    require((capture["qaIsolation"], capture["qaEffect"], capture["qaEffectState"]) == expected[view]
            and capture["bloomSettings"] == initial["bloomSettings"]
            and capture["qaPresentation"] == initial["qaPresentation"], "Wrong QA mode")
    grade = initial["gradeSettings"]
    expected_grade = grade
    ev = initial["qaExposureEv"]
    if view == "grade":
        expected_grade = dict(grade, toneMappingEnabled=False, saturation=1, contrast=1, tint=[1]*3)
        ev = grade["exposureEv"]
    require(capture["qaExposureEv"] == ev and capture["gradeSettings"] == expected_grade, "Grade drift")


def effect_regions(beauty, diagnostic):
    """Signed effect of bloom or grading in encoded display values, with clipping counts."""
    require(beauty.shape == diagnostic.shape == (720, 1280, 3)
            and beauty.dtype == diagnostic.dtype == np.uint8, "Invalid views")
    result = {}
    for name, (x, y, u, v) in REGIONS.items():
        shown = beauty[y:v, x:u]
        probe = diagnostic[y:v, x:u]
        delta = shown.astype(float) - probe
        result[name] = dict(changed=int(np.any(delta, axis=2).sum()), pixels=int(delta.size//3),
                            diagnostic255=(probe == 255).sum(axis=(0, 1)).tolist(),
                            meanRgb=delta.mean((0, 1)).tolist(),
                            meanLuma=float((delta @ [.2126, .7152, .0722]).mean()))
    return result


def checked_view(project, repaired, view):
    from .room_graphics_live import check_sync_log, verify_view, scene_signature
    from .room_graphics_restart import matrix_case
    require(view in ("scene", "beauty", "dark", "grade"), "Unknown diagnostic")
    checked(repaired / "summary.json", SUMMARY)
    summary = load(repaired / "summary.json")
    folder = project / view
    receipt = load(project / "prepared.json")
    before = repaired / "matrix/q2-s100/scene/result.json"
    checked(before, summary["groups"]["matrix/q2-s100/scene"]["report"])
    previous = load(before)
    result = verify_view(folder, matrix_case(2, 100), "scene", receipt["project"])
    proof = result["proof"]
    capture = load(folder / "frames/capture_manifest.json")
    manifest = before.parent / "frames/capture_manifest.json"
    checked(manifest, summary["groups"]["matrix/q2-s100/scene"]["manifest"])
    initial = load(manifest)
    check_effect(initial, capture, view)
    signature = result["signature"]
    if view != "scene":
        # The harness calls project lights "scene". Verify all actual pose and lighting fields.
        camera = dict(capture, qaLight=initial["qaLight"])
        if view == "grade":
            camera.update(gradeSettings=initial["gradeSettings"], qaExposureEv=initial["qaExposureEv"])
        signature = scene_signature(camera, load(folder / "runtime.json"))
        command = load(project / "scene/command.json")
        require(not any(arg.startswith("--qa-") for arg in command), "Unexpected QA option")
        expected = [arg.replace(str(project / "scene") + "/", str(folder) + "/")
                    .replace(str(project / "scene") + "\\", str(folder) + "\\") for arg in command]
        flags = ["--qa-camera", "scene", "--qa-light", "scene", "--qa-animation"]
        if view == "grade":
            flags += ["--qa-isolation", "pre-grade", "--qa-exposure", str(initial["gradeSettings"]["exposureEv"])]
        elif view == "dark":
            flags += ["--qa-effect", "bloom", "--qa-effect-state", "disabled"]
        index = expected.index("--game-actions")
        require(load(folder / "command.json") == expected[:index] + flags + expected[index:], "Diagnostic CLI drift")
    check_sync_log((folder / "player.log").read_bytes())
    require(result == load(folder / "result.json") and proof["prepared"] == sha(project / "prepared.json")
            and proof["host"] == summary["host"] and proof["player"] == summary["player"]
            and signature == previous["signature"] and result["gpu"] == previous["gpu"]
            and load(folder / "exit.json") == dict(code=0, log=sha(folder / "player.log")), "Mixed run")
    return pixels(folder / "frames/frame_000008.png", result["observation"]["frames"][-1])


def emission_report(assets, repaired, scalar, project, reference, original):
    """Separate mapped color, local QA effects and the CPU uniform-patch model."""
    checked(scalar / "reference.json", SCALAR_REPORT)
    receipt = load(scalar / "reference.json")["lamp"]
    checked(scalar / "scene/result.json", receipt["observation"])
    white = checked_view(scalar, repaired, "scene")
    require(response(reference, original, white)["after"] == receipt["after"], "Mixed scalar images")
    texture = emission_texture(assets, repaired)
    control = control_response(project, repaired, reference, original, blue=.5)
    tinted = checked_view(project, repaired, "beauty")
    frames = load(project / "scene/result.json")["observation"]["frames"]
    require(load(project / "beauty/result.json")["observation"]["frames"] == frames and len(frames) == 9,
            "QA beauty does not reproduce normal rendering")
    changes = response(reference, white, tinted)
    require(changes["after"] == control["after"] and changes["otherRegionsUnchanged"], "Tint control drift")
    probes = {key: checked_view(project, repaired, key) for key in ("dark", "grade")}
    manifest = load(project / "scene/frames/capture_manifest.json")
    grade, bloom = manifest["gradeSettings"], manifest["bloomSettings"]
    uniform = {name: uniform_emitter(texture["dominant"], strength, blue, grade, bloom)
               for name, strength, blue in (("baseline", 1.6, 1), ("white", 3.6, 1), ("tinted", 3.6, .5))}
    paths = {view: sha(project / view / "result.json") for view in ("scene", "beauty", *probes)}
    return dict(texture=texture, scalarReport=SCALAR_REPORT, views=paths, beautyFrames=frames,
                fixture=control["fixture"], testedFactor=[1, 1, .5], scalar=3.6, tintOnly=changes,
                grade=grade, bloom=bloom, uniformPatch=uniform,
                bloomContribution=effect_regions(tinted, probes["dark"]),
                gradeContribution=effect_regions(tinted, probes["grade"]))


LAMP_SCOPE = "37f3b50a599945ba14c161927878e42d16ab9e29ac1dbc77640f14226a70abc8"
ROOM_BASE = "368088f41190de986714e60b433d199e9c17814f7062dd8d737bfa160acd0ed2"


def lamp_delta(baseline, candidate):
    """Count every changed RGB pixel, including changes below the three-level threshold."""
    require(baseline.shape == candidate.shape == (720, 1280, 3)
            and baseline.dtype == candidate.dtype == np.uint8, "Expected matched 720p RGB frames")
    delta = np.abs(candidate.astype(np.int16) - baseline).max(axis=2)
    counts = {}
    for key, (x, y, u, v) in {**ROOM_REGIONS, "books": REGIONS["books"]}.items():
        area = delta[y:v, x:u]
        counts[key] = dict(changed=int(np.count_nonzero(area)), over3=int(np.count_nonzero(area > 3)))
    counts["frame"] = dict(changed=int(np.count_nonzero(delta)), over3=int(np.count_nonzero(delta > 3)))
    counts["outsideLampROI"] = {k: n - counts["lamp"][k] for k, n in counts["frame"].items()}
    return counts


def lamp_findings(frames, measurements):
    require(len(frames) == 9, "Expected nine registered frames")
    rim = measurements["rim"]
    return dict(spillFrames=[i for i, row in enumerate(frames) if row["outsideLampROI"]["changed"]],
                rimExcess=rim["testLuma"] - rim["nativeLuma"],
                rimRgbMae=rim["rgbMae"])


def lamp_diagnostics(original, base, point, near):
    """Recompute the two isolated C49 lighting experiments without launching a player."""
    def pinned(path, digest):
        checked(path, digest)
        return load(path)

    summary = pinned(base / "summary.json", ROOM_BASE)
    scope = pinned(near / "scope.json", LAMP_SCOPE)
    row = pinned(original / "publication.json", PUBLICATION)["frames"]["Cloudy-00"]
    source = pinned(original / "frames" / row["metadata"], row["metadataSHA256"])
    reference = pixels(original / "frames/Cloudy-00.png", row["colorSHA256"])
    geometry = pinned(point / "geometry.json", scope["geometry"])
    visible = point / "Cloudy-visible.npy"
    checked(visible, geometry["reference"]["Cloudy"]["visible"])
    y, x = np.load(visible, allow_pickle=False)
    left, top, right, bottom = REGIONS["rim"]
    rim = (x >= left) & (x < right) & (y >= top) & (y < bottom)
    require(int(rim.sum()) == geometry["geometry"]["Cloudy"]["coverage"]["rim"]["matched"],
            "Depth match count changed")
    fixture = np.zeros(reference.shape[:2], dtype=bool)
    fixture[y, x] = True
    y, x = y[rim], x[rim]

    def rim_mean(frame):
        return float((frame[y, x].astype(float) @ [.2126, .7152, .0722]).mean())

    def scene(root, digest):
        folder = root / "matrix/q2-s100/scene"
        receipt = pinned(folder / "result.json", digest)
        obs = receipt["observation"]
        capture = pinned(folder / "frames/capture_manifest.json", obs["capture"])
        check_camera(source, capture)
        require(receipt["proof"]["player"] == summary["player"] and obs["case"] == "q2-s100"
                and len(obs["frames"]) == 9, "Unexpected player or frame set")
        return receipt["signature"], [pixels(folder / f"frames/frame_{i:06}.png", h)
                                      for i, h in enumerate(obs["frames"])]

    key = summary["groups"]["q2-s100/scene"]["report"]
    signature, baseline = scene(base, key)
    before = regions(reference, baseline[-1])
    static = {k: dict(source=v["nativeLuma"], luminance=[v["testLuma"]], rgbMAE=[v["rgbMae"]])
              for k, v in before.items()}
    report = dict(sourceFrame=row["frame"], sourceQuality=None, sourceScale=None,
                  scope=LAMP_SCOPE, baseline=ROOM_BASE, player=summary["player"], controls={},
                  order=["spot", "point", "near"], visibleRim=dict(samples=len(y), source=rim_mean(reference),
                                                                  spot=rim_mean(baseline[-1])))
    for label, root, digest in (("point", point, scope["prior"]), ("near", near, scope["comparison"])):
        comparison = pinned(root / "comparison.json", digest)
        shot = pinned(root / "shot.json", comparison["shot"])
        require(shot["original"] == key and shot["sync"] and shot["geometry"] == scope["geometry"],
                "Mismatched lighting control")
        observed, frames = scene(root, shot["result"])
        if label == "near":
            require(observed["actualNodeCount"] == 617, "Missing diagnostic light")
            observed = observed["original616"]
        require(observed == signature, "Camera or pose mismatch")
        deltas = [lamp_delta(a, b) for a, b in zip(baseline, frames)]
        for i, counts in enumerate(deltas):
            prior = scope["rows"][i]
            require(prior["frame"] == i and all(prior[label][area][k] == n for area, values in counts.items()
                                                for k, n in values.items()), "Lighting spill mismatch")
        after = regions(reference, frames[-1])
        for k, values in after.items():
            static[k]["luminance"].append(values["testLuma"])
            static[k]["rgbMAE"].append(values["rgbMae"])
        report["visibleRim"][label] = rim_mean(frames[-1])
        for name in ("source", "spot", label):
            expected = comparison["visible"]["rim"][name]["luma"]
            require(np.isclose(report["visibleRim"][name], expected, rtol=0, atol=1e-8), "Visible rim mismatch")
        outside = int(np.count_nonzero(np.any(frames[-1] != baseline[-1], axis=2) & ~fixture))
        require(outside == scope["rows"][-1][label]["outsideDepthMatch"]["changed"], "Fixture spill mismatch")
        report["controls"][label] = dict(comparison=digest, frames=deltas, finalOutsideDepthMatch=outside,
                                         findings=lamp_findings(deltas, after))
    require(static == scope["staticFinal"], "Static lamp measurement mismatch")
    report["staticFinal"] = static
    return report


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--original", type=Path, required=True)
    parser.add_argument("--lamp-runs", type=Path, nargs=3, metavar=("BASE", "POINT", "NEAR"))
    for key in ("recordings", "repaired", "output"):
        parser.add_argument("--" + key, type=Path)
    parser.add_argument("--control", type=Path)
    parser.add_argument("--emission", type=Path)
    parser.add_argument("--unity-assets", type=Path)
    args = parser.parse_args()
    if args.lamp_runs:
        if any((args.recordings, args.repaired, args.output, args.control, args.emission, args.unity_assets)):
            parser.error("--lamp-runs accepts only --original and prints diagnostics to stdout")
        print(json.dumps(lamp_diagnostics(args.original, *args.lamp_runs), allow_nan=False))
        return
    if not (args.recordings and args.repaired and args.output):
        parser.error("Expected --recordings, --repaired and --output")
    if args.emission or args.unity_assets:
        require(args.emission and args.unity_assets and args.control, "Need scalar and tint controls and Unity assets")
    result, baseline, reference = audit(args.original, args.recordings, args.repaired,
                                        include_emission=args.emission is not None)
    if args.control is not None:
        result["lamp"] = control_response(args.control, args.repaired, reference, baseline)
    if args.emission:
        result["emission"] = emission_report(args.unity_assets, args.repaired, args.control, args.emission,
                                             reference, baseline)
    save_json(args.output, result)
    print(sha(args.output))


if __name__ == "__main__":
    main()
