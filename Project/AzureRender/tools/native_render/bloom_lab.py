"""Generate a self-contained folded fabric and HDR emission fixture from analytic geometry."""
import base64
import json
from pathlib import Path

import numpy as np
from PIL import Image

from native_render.light_lab import generate


def _write(path, value):
    path.write_text(json.dumps(value, indent=2) + "\n", encoding="utf-8")


def _surface(model, positions, triangles, slot, normals=None):
    positions = np.asarray(positions, dtype="<f4")
    if normals is None:
        normals = np.tile([0, 0, 1], (len(positions), 1))
    arrays = (positions, np.asarray(normals, dtype="<f4"),
              np.zeros((len(positions), 2), dtype="<f4"), np.asarray(triangles, dtype="<u2").ravel())
    blob = b"".join(array.tobytes() for array in arrays)
    buffer = len(model["buffers"])
    model["buffers"].append({"byteLength": len(blob),
        "uri": "data:application/octet-stream;base64," + base64.b64encode(blob).decode()})
    offset = 0
    first = len(model["accessors"])
    for index, array in enumerate(arrays):
        model["bufferViews"].append(dict(buffer=buffer, byteOffset=offset, byteLength=array.nbytes))
        entry = dict(bufferView=len(model["bufferViews"]) - 1, componentType=5123 if index == 3 else 5126,
                     count=len(array), type=("VEC3", "VEC3", "VEC2", "SCALAR")[index])
        if index == 0:
            entry.update(min=array.min(axis=0).tolist(), max=array.max(axis=0).tolist())
        model["accessors"].append(entry)
        offset += array.nbytes
    model["meshes"][0]["primitives"].append(dict(material=slot, indices=first + 3,
        attributes=dict(POSITION=first, NORMAL=first + 1, TEXCOORD_0=first + 2)))


def _fabric(model, ambient):
    profile = dict(schemaVersion=1, shadowScale=.88, lightingInputs="host-scene-radiance",
                   shadowMask="none", baseAo="albedo-alpha",
                   lighting=dict(schemaVersion=1, ambientColor=ambient, mainColor=[1, 1, 1]))
    fabric = {"schemaVersion": 2, "class": "fabric", "features": ["diffuse-ramp"],
              "shadowColorLut": dict(schemaVersion=1, texture=1, flipV=False),
              "diffuseRamp": dict(schemaVersion=1, texture=2), "styleParameters": [1, 1, 0, 0],
              "nprDiffuse": profile}
    model["materials"].append(dict(extras=dict(azureRenderMaterial=fabric),
        pbrMetallicRoughness=dict(baseColorTexture=dict(index=0), metallicFactor=0, roughnessFactor=.58)))
    # Vary fold spacing and drape across the hanging swatch. Derive normals from the surface.
    v, u = np.mgrid[0:1:41j, 0:1:129j]
    phase = 9 * np.pi * u + .6 * np.sin(8 * u + v * 2)
    x = -1.75 + (u - .5) * (2.86 - .51 * v)
    y = -1.48 + 2.98 * v + .08 * np.cos(phase) - .14 * np.sin(np.pi * u)
    z = .18 * np.sin(phase) + .052 * np.sin(2 * phase + v * 2.6) + .24 * np.sin(u * 4 + v * 2)
    positions = np.stack((x, y, z), axis=-1)
    dv, du = np.gradient(positions, axis=(0, 1))
    normal = np.cross(du, dv)
    normal /= np.linalg.norm(normal, axis=2, keepdims=True)
    indices = np.arange(u.size).reshape(u.shape)[:-1, :-1].ravel()
    faces = indices[:, None] + [0, 1, 130, 0, 130, 129]
    _surface(model, positions.reshape(-1, 3), faces, 0, normal.reshape(-1, 3))


def _emitter(model, color, strength, center, width, low, high, depth, bend=0):
    slot = len(model["materials"])
    model["materials"].append(dict(emissiveFactor=color,
        extensions={"KHR_materials_emissive_strength": dict(emissiveStrength=strength)},
        pbrMetallicRoughness=dict(baseColorFactor=[0, 0, 0, 1], metallicFactor=0, roughnessFactor=1)))
    vertices, faces = [], []
    steps = 64 if bend else 1
    for i in range(steps + 1):
        t = i / steps
        x = center + bend * (np.sin(6 * t) + t)
        r = width * (.003 + np.sin(np.pi * t ** .58) * (1 - .54 * t) if bend else 1)
        vertices.extend([[x + side * r, low + (high - low) * t, depth] for side in (-1, 1)])
        if i:
            a = 2 * i - 2
            faces.append([a, a + 1, a + 3, a, a + 3, a + 2])
    _surface(model, vertices, faces, slot)


def create(folder: Path, *, neutral_ambient=False, neutral_fill=False, balanced=False, spatial=False):
    generate(folder, "directional-back")
    neutral_ambient |= balanced
    neutral_fill |= balanced
    model = json.loads((folder / "plane.gltf").read_bytes())
    model.update(buffers=[], bufferViews=[], accessors=[], materials=[], meshes=[dict(primitives=[])],
                 extensionsUsed=["KHR_materials_emissive_strength"],
                 images=[dict(uri=name + ".png") for name in ("base", "lut", "ramp")],
                 textures=[dict(source=i) for i in range(3)])
    for name, size, color in (("base", (1, 1), (53, 53, 53, 232)),
                              ("lut", (4, 2), (45, 45, 45, 255)), ("ramp", (2, 1), (136, 136, 136, 128))):
        Image.new("RGBA", size, color).save(folder / (name + ".png"))
    _fabric(model, [.5, .5, .5] if neutral_ambient else [.63, .78, 1.18])
    _emitter(model, [.005, .008, .014], 1, 0, 4, -2.1, 2.1, -1)
    _emitter(model, [1, .12, .02], 2.4, .84, .48, -1.26, .84, .1, .17)
    _emitter(model, [1, .29, .03], 4.5, 1.04, .39, -1.28, .46, .2, -.18)
    _emitter(model, [1, .59, .09], 6, .88, .3, -1.22, .12, .3, .08)
    _emitter(model, [.46, .76, 1], 4, 2.38, .083, -1.3, 1.34, .1)
    _emitter(model, [.46, .76, 1], 4, 2.89, .005, -1.3, 1.34, .1)
    _write(folder / "plane.gltf", model)
    level = json.loads((folder / "level.azurelevel").read_bytes())
    level["nodes"][1]["components"]["azure.camera"]["data"]["orthographicHeight"] = 4
    level["lights"][0].update(intensity=1.5)
    level["nodes"].append(dict(id="fill", components={"azure.transform":
        dict(type="azure.transform", version=1, data=dict(translation=[-.25, 1.9, 1.4]))}))
    level["lights"].append(dict(id="fill", nodeId="fill", intensity=.53 if neutral_fill else .82,
        color=[1, .98, .96] if neutral_fill else [.65, .81, 1], radius=6, shape=dict(type="point")))
    level["renderSettings"].update(bloomEnabled=True, bloomThreshold=1.05 if balanced else .8,
        bloomStrength=.095 if balanced else .16, antiAliasing=int(spatial),
        saturation=1, contrast=1, exposure=0,
        nprLighting=dict(schemaVersion=1, enabled=True, ambientColor=[1, 1, 1], ambientDirection=[0, 1, 0],
            directionBias=.15, directionGain=1.5, directionFloor=.5, outdoorGain=1.05, shadowAmbientGain=.8,
            indoorMix=0, litAmbientMix=0, mainColorMix=1, shadowOverride=0, useSceneIrradiance=False))
    _write(folder / "level.azurelevel", level)

def measure(image):
    """Measure unscaled display bytes in this fixture's 1080p camera."""
    rgb = np.asarray(image.convert("RGB"), dtype=float)
    if rgb.shape != (1080, 1920, 3):
        raise ValueError("Expected the 1920 x 1080 fixture camera")
    cloth = rgb[250:840, 230:760]
    luma = cloth @ [.2126, .7152, .0722]
    return dict(clothMeanRgb=cloth.mean((0, 1)).round(3).tolist(),
                clothSpread=round(float(np.diff(np.percentile(luma, [10, 90]))[0]), 3),
                flameRed=rgb[498, 1127:1132, 0].astype(int).tolist(),
                columnBlue=rgb[550, 1575:1580, 2].astype(int).tolist(),
                lineBlue=rgb[550, 1734:1739, 2].astype(int).tolist())


def verify(folder: Path):
    """Check camera identity, disabled control, neutral cloth and near-edge falloff."""
    camera = None
    results = {}
    for case in ("base", "disabled", "ambient", "fill", "balanced"):
        frames = folder / case / "frames"
        metadata = json.loads((frames / "capture_manifest.json").read_bytes())
        shot = {key: metadata[key] for key in ("qaCameraPosition", "qaCameraTarget", "cameraUp", "cameraLens")}
        if camera is not None and shot != camera:
            raise ValueError(f"Camera mismatch in {case}")
        camera = shot
        with Image.open(frames / "frame_000000.png") as photo:
            results[case] = measure(photo)

    for name in ("lineBlue", "columnBlue", "flameRed"):
        off = results["disabled"][name]
        if max(off) - min(off) > 1:
            raise ValueError(f"Uneven control background at {name}")
        for case in ("base", "balanced"):
            values = results[case][name]
            if values[0] != off[0] or not (values[1] < values[2] < values[3] < values[4]):
                raise ValueError(f"Non-monotone bloom at {case}/{name}: {values}")
    for case, item in results.items():
        red, _, blue = item["clothMeanRgb"]
        if case in ("balanced", "ambient") and abs(blue - red) >= 2:
            raise ValueError(f"Residual cloth tint in {case}")
        if case in ("base", "fill") and blue - red < 10:
            raise ValueError(f"Missing cool control in {case}")
        if item["clothSpread"] < 7:
            raise ValueError(f"Lost cloth folds in {case}")
    return dict(camera=camera, measurements=results)


if __name__ == "__main__":
    import argparse
    import subprocess

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--player", type=Path, required=True)
    parser.add_argument("--resources", type=Path, required=True, help="Root containing shaders/")
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    for variant in ("base", "disabled", "ambient", "fill", "balanced"):
        trial = output / variant
        create(trial / "sample", neutral_ambient=variant == "ambient",
               neutral_fill=variant == "fill", balanced=variant == "balanced")
        command = [str(args.player.resolve()), "--project", str(trial / "sample/lab.azureproject"),
                   "--resource-root", str(args.resources.resolve()), "--save-root", str(trial / "save"),
                   "--width", "1920", "--height", "1080", "--headless", "--fixed-frame-step",
                   "--qa-camera", "scene", "--qa-light", "scene", "--capture-frames", "1",
                   "--capture-dir", str(trial / "frames")]
        if variant == "disabled":
            command += ["--qa-effect", "bloom", "--qa-effect-state", "disabled"]
        subprocess.run(command, cwd=trial, check=True)
    _write(output / "measurements.json", verify(output))
