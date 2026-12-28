"""Build and verify an isolated upright-idle presentation preview.

The source project and the frozen timing editor remain read-only.  The preview
copies the project and editor into a managed run, authors the presentation
pose on each copied subject and installs a flat showcase background.
"""

from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys


ENGINE = Path(__file__).resolve().parents[4]
PROJECT = ENGINE / "projects" / "npr-study"
FROZEN_EDITOR = ENGINE / "dist" / "npr-study-editor"
SHADER_SOURCE = ENGINE / "shaders" / "background.frag"
GLSLC = Path(os.environ.get("VULKAN_SDK", "D:/Tools/VulkanSDK/1.4.350.0")) / "Bin" / "glslc.exe"
RDC_REFERENCE = ENGINE / "experiments" / "thesis" / "materials" / "final-rewrite-v8" / "evidence" / "rdc-upright-line-space.json"
UE_REFERENCE = Path("D:/UE/UE Projects/UE_A2/UE_A2")


def sha(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def write_json(path: Path, value: object) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


def source_identity() -> dict[str, str]:
    names = ["project.azureproject", "npr-study.json", "assets/idle.json", "config/expression-PortraitBalance.json"]
    names.extend(f"assets/{path.name}" for path in sorted((PROJECT / "assets").glob("*.azurelevel")))
    return {name: sha(PROJECT / name) for name in names}


def shader_variant(source: str) -> str:
    start = "        // An untextured studio cyclorama."
    end = "        outputNormal = "
    if source.count(start) != 1 or end not in source.split(start)[1]:
        raise RuntimeError("background shader marker not found")
    # Frame 10401, character showcase. Keep lighting independent of the flat set.
    replacement = """        vec2 uv = screenUv;
        const float horizon = 0.62;
        float depth = uv.y - horizon;
        float px = max(fwidth(uv.y), 0.0001);
        vec3 wall = vec3(0.49);
        vec3 floorColor = vec3(0.225);
        float x = abs(uv.x - 0.5);
        float upright = min(abs(x - 0.19), min(abs(x - 0.34), abs(x - 0.45)));
        float beam = min(abs(uv.y - 0.10 - 0.38 * x), abs(uv.y - 0.34 + 0.25 * x));
        float guide = min(upright * 1.78, beam);
        wall -= vec3(0.084 * (1.0 - smoothstep(0.0, px, guide)));
        // Arc widths grow toward the camera. Both ground and wall stay solid.
        vec2 q = vec2(uv.x, depth * 2.8);
        float arc = min(abs(length(q - vec2(0.86, 0.88)) - 0.56),
                        abs(length(q - vec2(-0.18, 0.12)) - 0.45));
        float width = 0.009 * max(depth, 0.0);
        float aa = max(fwidth(arc) * 0.55, px);
        floorColor += vec3(0.078 * (1.0 - smoothstep(width, width + aa, arc)));
        outputColor = vec4(depth < 0.0 ? wall : floorColor, 1.0);
"""
    return source[:source.index(start)] + replacement + source[source.index(end, source.index(start)):]


def compile_shaders(editor: Path, output: Path) -> dict[str, str]:
    source = shader_variant(SHADER_SOURCE.read_text(encoding="utf-8"))
    output.mkdir(parents=True, exist_ok=True)
    source_path = output / "background.presentation.frag"
    source_path.write_text(source, encoding="utf-8")
    variants = {
        "background.frag.spv": [],
        "background_bindless.frag.spv": ["-DAZURE_BINDLESS=1"],
        "background_samples.frag.spv": ["-DAZURE_GEOMETRY_SAMPLES=1"],
        "background_bindless_samples.frag.spv": ["-DAZURE_GEOMETRY_SAMPLES=1", "-DAZURE_BINDLESS=1"],
    }
    if not GLSLC.is_file():
        raise RuntimeError(f"glslc not found: {GLSLC}")
    shader_dir = editor / "shaders"
    hashes: dict[str, str] = {}
    for name, defines in variants.items():
        target = shader_dir / name
        command = [str(GLSLC), "-I", str(SHADER_SOURCE.parent), *defines, str(source_path), "-o", str(target)]
        subprocess.run(command, check=True, capture_output=True, text=True)
        hashes[name] = sha(target)
    return hashes


def copy_project(destination: Path) -> None:
    shutil.copytree(PROJECT, destination, ignore=shutil.ignore_patterns(".azure", "__pycache__"))
    configure_project(destination)


def configure_project(destination: Path) -> None:
    destination = destination.resolve()
    if destination == PROJECT.resolve():
        raise ValueError("Presentation settings require a separate project copy")
    study_path = destination / "npr-study.json"
    study = json.loads(study_path.read_text(encoding="utf-8"))
    study.update(editorChrome="study", preservePathAcrossScenes=True)
    study["posePreset"]["showToggle"] = False
    pose = json.loads((destination / "config/expression-PortraitBalance.json").read_text(encoding="utf-8"))
    # azure.animator stores its authored expression as a serialized JSON string.
    expression = json.dumps(pose, ensure_ascii=False, separators=(",", ":"))
    levels = {}
    for scene, label in zip(study["scenes"], ("Portrait", "Detail", "Path Compare"), strict=True):
        scene.update(label=label, clip=0, initialTime=0.0 if scene["animate"] else 0.7)
        level_path = (destination / "assets" / scene["file"].removeprefix("assets:/")).resolve()
        if level_path.parent != destination / "assets" or level_path.suffix != ".azurelevel":
            raise ValueError("Expected a local presentation level")
        level = json.loads(level_path.read_text(encoding="utf-8"))
        subject, = (node for node in level["nodes"] if node["id"] == scene["subject"])
        animator = subject["components"]["azure.animator"]["data"]
        animator.update(expression=expression, expressionWeight=1.0)
        settings = level["renderSettings"]
        settings.update({
            "outline": 0.85,
            "background": True,
            "skyMode": 2,
            "skyColor": [0.92, 0.95, 0.99],
            "skyIntensity": 0.78,
            "vignetteStrength": 0.0,
        })
        levels[level_path] = level
    idle_path = destination / "assets" / "idle.json"
    idle = json.loads(idle_path.read_text(encoding="utf-8"))
    idle["initial"] = "idle"
    idle["states"][0]["clip"] = 0
    files = {study_path: study, idle_path: idle, **levels}
    if any(path.resolve() != path or path.stat().st_nlink != 1 for path in files):
        raise ValueError("Presentation settings require private copies of all project files")
    for path, document in files.items():
        write_json(path, document)


def run_preview(run: Path) -> dict[str, object]:
    baseline = source_identity()
    reference = json.loads(RDC_REFERENCE.read_text(encoding="utf-8"))
    if reference.get("status") != "passed" or reference.get("idleClip") != 0:
        raise RuntimeError("RDC reference does not describe the approved clip-0 presentation")
    root = run / "presentation-preview"
    project = root / "project"
    editor = root / "editor"
    captures = root / "captures"
    root.mkdir(parents=True, exist_ok=False)
    copy_project(project)
    shutil.copytree(FROZEN_EDITOR, editor)
    shader_hashes = compile_shaders(editor, root / "shader-source")
    captures.mkdir()
    exe = editor / "AzureRender.exe"
    env = dict(os.environ)
    env.update(AZURERENDER_RESOURCE_ROOT=str(editor), AZURERENDER_EDITOR_CONFIG=str(root / "config"),
               VK_LOADER_LAYERS_DISABLE="~implicit~")
    for key in ("AZURERENDER_EDITOR_UI_ACTIONS", "VK_INSTANCE_LAYERS", "VK_LAYER_SETTINGS_PATH"):
        env.pop(key, None)
    command = [str(exe), "--editor-project", str(project / "project.azureproject"),
               "--editor-close-policy", "discard", "--width", "1920", "--height", "1080",
               "--set", "editor.language=1",
               "--runtime-report", str(root / "runtime.json"), "--capture-dir", str(captures),
               "--capture-frames", "36", "--fixed-frame-step"]
    with (root / "editor.log").open("w", encoding="utf-8") as log:
        process = subprocess.run(command, cwd=root, env=env, stdout=log, stderr=subprocess.STDOUT, timeout=240)
    if process.returncode:
        raise RuntimeError(f"editor exited with {process.returncode}")
    report = json.loads((root / "runtime.json").read_text(encoding="utf-8"))
    if report["editorWorkspace"]["uiErrors"] or not report["nprStudy"]["active"]:
        raise RuntimeError("editor rejected the presentation preview")
    after = source_identity()
    if after != baseline:
        raise RuntimeError("timing source changed while building presentation preview")
    manifest = {
        "schemaVersion": 1,
        "status": "passed",
        "createdUtc": dt.datetime.now(dt.timezone.utc).isoformat(),
        "animationClip": 0,
        "animationSource": "projects/npr-study/assets/idle.json",
        "backgroundVariant": "flat-showcase-lines",
        "backgroundReference": "docs/acceptance/nr/evidence/2026-10-22/native-game-captures.json#10401",
        "sourceRdc": "rdc-upright-line-space-2",
        "referenceFrames": reference["frames"],
        "referenceCaptureStatus": reference["captureStatus"],
        "sourceComparison": {
            "ueProject": str(UE_REFERENCE).replace("\\", "/"),
            "ueProjectPresent": UE_REFERENCE.is_dir(),
            "ueCharacter": "SKM_Manny_Simple",
            "ueIdle": "MM_Idle",
            "ueAssetFormat": "Unreal .uasset/.umap",
            "ueSelection": "not-used",
            "ueReason": "UE Manny assets are engine-specific binaries and use a different character/scene. No stable AzureRender import path was available for this isolated preview.",
            "selectedSource": "rdc-upright-line-space-2",
            "selectedReason": "Clip 0 matches the native rig. The neutral set follows frame 10401 with flat colors.",
        },
        "shaderVariants": shader_hashes,
        "captureFrames": len(list(captures.glob("*.png"))),
        "runtime": {"scene": report["nprStudy"]["scene"], "uiErrors": report["editorWorkspace"]["uiErrors"],
                    "recordedFrames": report["nprStudy"]["recordedFrames"]},
        "timingBaseline": {"sourceSha256": baseline, "sourceUnchanged": after == baseline,
                           "timingEditor": str(FROZEN_EDITOR.relative_to(ENGINE)).replace("\\", "/")},
    }
    write_json(root / "presentation-preview-manifest.json", manifest)
    write_json(root / "timing-baseline-source-sha256.json", baseline)
    return manifest


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    manifest = run_preview(args.output.resolve())
    print(json.dumps(manifest, ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
