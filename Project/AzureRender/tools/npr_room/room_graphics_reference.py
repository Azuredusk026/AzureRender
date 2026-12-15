"""Compare registered room lighting and isolated sampling controls in image space."""

import argparse
from copy import deepcopy
from pathlib import Path

import numpy as np
from PIL import Image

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


def lamp_control(source, strength):
    """Change only the scalar on the mapped fixture material in a detached document."""
    require(type(strength) in (float, int) and 0 < strength <= 3.6, "Invalid emission strength")
    result = deepcopy(source)
    material, = result["materials"]
    require(material["name"] == "mt_komono" and material["emissiveTexture"]["index"] == 1
            and material["emissiveFactor"] == [1, 1, 1], "Unexpected fixture binding")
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
        require(any(v["name"] == "_UseEmission" and v["value"] == 1 for v in material["floats"])
                and any(v["name"] == "_EmissionMap" and v["texture"] == "t_komono_00_emi"
                        for v in material["textures"]), "Source emission absent")
        source = pixels(metadata.with_suffix(".png"), row["colorSHA256"])
        sample = pixels(folder / "scene/frames/frame_000008.png", receipt["frames"][-1])
        manifest = folder / "scene/frames/capture_manifest.json"
        checked(manifest, receipt["manifest"])
        data[weather] = dict(source=source, record=record, report=dict(frame=row["frame"],
            raw=row["colorSHA256"], quality=None, scalePercent=None, visual=receipt["frames"][-1],
            cameraError=check_camera(record, load(manifest)), regions=regions(source, sample)))
    return data


def audit(original, recordings, repaired):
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
    return dict(summary=SUMMARY, regions=REGIONS, main616Cloudy=cases, controls=controls,
                visual587={k: v["report"] for k, v in refs.items()}), native, cloud["source"]


def control_response(project, repaired, reference, baseline):
    """Recheck the isolated scalar-only project and its instrumented 9-frame output."""
    from .room_graphics_live import check_sync_log, verify_view
    from .room_graphics_restart import matrix_case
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
    require(load(stage / FIXTURE) == lamp_control(load(repaired / "room/p" / FIXTURE), 3.6), "Wrong lamp control")
    before = repaired / "matrix/q2-s100/scene/result.json"
    checked(before, summary["groups"]["matrix/q2-s100/scene"]["report"])
    previous = load(before)
    result = verify_view(folder, matrix_case(2, 100), "scene", receipt["project"])
    proof = result["proof"]
    check_sync_log((folder / "player.log").read_bytes())
    require(result == load(folder / "result.json") and proof["prepared"] == sha(project / "prepared.json")
            and proof["host"] == summary["host"] and proof["player"] == summary["player"]
            and result["signature"] == previous["signature"] and result["gpu"] == previous["gpu"]
            and load(folder / "exit.json") == dict(code=0, log=sha(folder / "player.log")), "Mixed run")
    image = pixels(folder / "frames/frame_000008.png", result["observation"]["frames"][-1])
    return dict(fixture=inputs[FIXTURE], source=FIXTURE_SHA, observation=sha(folder / "result.json"),
                initial=1.6, tested=3.6, **response(reference, baseline, image))


def main():
    parser = argparse.ArgumentParser()
    for key in ("original", "recordings", "repaired", "output"):
        parser.add_argument("--" + key, type=Path, required=True)
    parser.add_argument("--control", type=Path)
    args = parser.parse_args()
    result, baseline, reference = audit(args.original, args.recordings, args.repaired)
    if args.control is not None:
        result["lamp"] = control_response(args.control, args.repaired, reference, baseline)
    save_json(args.output, result)
    print(sha(args.output))


if __name__ == "__main__":
    main()
