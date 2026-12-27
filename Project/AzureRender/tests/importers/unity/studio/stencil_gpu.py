"""Import a transparent stencil writer and an oversized additive reader."""
import argparse
import math
from pathlib import Path
import tempfile

import numpy as np

from generate import Geometry, block, generate, write
from pipeline_gpu import capture, compile_project, read, write as write_json


def plate(root, name, number, z, half_size, color, queue, settings):
    saved = {"m_Colors": [{"_BaseColor": dict(zip("rgba", color))}],
             "m_Floats": [{k: v} for k, v in {"_Cull": 0, "_StencilRef": 19, **settings}.items()]}
    material = {"m_Name": name, "m_CustomRenderQueue": queue, "m_SavedProperties": saved}
    ref = write(root, name + ".mat", block(21, 2100000, "Material", material), 2100000)
    xy = [(-1, -1), (1, -1), (1, 1), (-1, 1)]
    geometry = Geometry()
    geometry.quad(name, [np.array([x*half_size[0], .25+y*half_size[1], z]) for x, y in xy],
                  [(0, 0, -1)]*4, [(0, 0), (1, 0), (1, 1), (0, 1)])
    return geometry.renderable(root, name, number, {name: ref})


def prepare(folder):
    source = folder / "source"
    generate(source)
    root = source / "Assets"
    with (root / "Probes.unity").open("a", encoding="utf-8") as stream:
        stream.write(plate(root, "Window", 280, -2, (.31, .17), (1, 1, 1, 0), 2460,
                           {"_Surface": 1, "_SrcBlend": 5, "_DstBlend": 10, "_StencilComp": 8,
                            "_StencilPass": 2, "_ZTest": 4, "_ZWrite": 1}))
        stream.write(plate(root, "Glint", 290, -1.5, (1, .65), (.12, .28, .82, 1), 3100,
                           {"_AsUnlit": 1, "_SrcBlend": 1, "_DstBlend": 1, "_StencilComp": 3,
                            "_StencilPass": 0, "_ZTest": 0, "_ZWrite": 0}))
    project = folder / "studio"
    compile_project(source, "Assets/Probes.unity", project, strict=True)
    if not read(project / "project.azureproject").get("materialStencil"):
        raise RuntimeError("Project has no stencil attachment")
    return project


def run(player, folder, validation):
    project = prepare(folder)
    scene = project / "assets/scene.azurelevel"
    level = read(scene)
    # Check the stencil footprint before edge filtering. A clipped specular
    # highlight on the BRDF spheres cannot show any further additive energy.
    level["renderSettings"].update(antiAliasing=0, bloomEnabled=False, lutContribution=0, exposure=-1)
    nodes = {n["id"]: n for n in level["nodes"]}
    nodes["mesh-231"]["components"]["azure.renderable"]["data"]["visible"] = False
    frames = {}
    for writer, reader in ((False, False), (False, True), (True, False), (True, True)):
        name = f"writer-{int(writer)}-reader-{int(reader)}"
        for key, visible in (("mesh-281", writer), ("mesh-291", reader)):
            nodes[key]["components"]["azure.renderable"]["data"]["visible"] = visible
        write_json(scene, level)
        image, info = capture(player, project, folder / name, 2, [0, .25, 5.9, 0, .25, 0, 39])
        manifest = read(folder / name / "frames/capture_manifest.json")
        if manifest["antiAliasing"] or info["bloom"]["enabled"]:
            raise RuntimeError("Unexpected filtering of the stencil boundary")
        if info["maxDrift"] > 1 or info["validation"] != (validation == "enabled"):
            raise RuntimeError(f"Unstable frame or unexpected validation mode in {name}")
        frames[writer, reader] = image
    if not np.array_equal(frames[False, False], frames[False, True]):
        raise RuntimeError("Additive surface visible without a stencil writer")
    delta = np.abs(frames[True, False] - frames[True, True]).max(axis=2)
    # Project the transparent writer independently of the renderer.
    scale = (540 / 2) / math.tan(math.radians(39 / 2)) / (5.9 - 2)
    y, x = np.indices(delta.shape)
    margin = np.maximum(np.abs(x + .5 - 480) - .31*scale, np.abs(y + .5 - 270) - .17*scale)
    inside = margin < -1
    outside = int(np.count_nonzero(delta[margin > 1]))
    misses = int(np.count_nonzero(delta[inside] < 2))
    clipped = int(np.count_nonzero(np.min(frames[True, False][inside], axis=1) >= 254))
    if outside or misses or clipped:
        raise RuntimeError(f"Stencil mismatch: {outside} outside, {misses} missing, {clipped} clipped")
    print("Additive reflection pixels", int((delta >= 2).sum()), "outside", outside, "interior", int(inside.sum()))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--player", type=Path, required=True)
    parser.add_argument("--expected-validation", choices=("enabled", "disabled"), required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        run(args.player.resolve(), Path(tmp), args.expected_validation)
