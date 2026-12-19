"""Import Manny from a locally installed Unreal Engine 5.8 template."""
import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

from bake import bake, write_json
from samples import ROOT, SAMPLES, WORKSHOP, install_local, project

TEMPLATE = "Templates/TemplateResources/High/Characters/Content/Mannequins"
PLUGINS = ("PythonScriptPlugin", "GLTFExporter", "EditorScriptingUtilities")


def export(ue, source, job):
    editor = ue / "Engine/Binaries/Win64/UnrealEditor-Cmd.exe"
    if not editor.is_file() or not (source / "Meshes/SKM_Manny_Simple.uasset").is_file():
        raise FileNotFoundError("Missing UnrealEditor-Cmd.exe or the UE5 Mannequins template")
    sandbox = job / "UE"
    shutil.copytree(source, sandbox / "Content/Characters/Mannequins")
    (sandbox / "Config").mkdir()
    (sandbox / "Config/DefaultEngine.ini").write_text(
        "[/Script/EngineSettings.GameMapsSettings]\nEditorStartupMap=/Engine/Maps/Entry\n"
        "GameDefaultMap=/Engine/Maps/Entry\n\n[/Script/Engine.RendererSettings]\n"
        "r.RayTracing=False\nr.DefaultFeature.AutoExposure=False\n", encoding="ascii")
    manifest = sandbox / "MannyExport.uproject"
    write_json(manifest, dict(FileVersion=3, EngineAssociation="5.8",
                              Plugins=[dict(Name=name, Enabled=True) for name in PLUGINS]))
    script = job / "export_ue.py"
    shutil.copyfile(Path(__file__).with_name(script.name), script)
    command = [str(editor), str(manifest), "-run=pythonscript", f"-script={script}",
               "-unattended", "-nullrhi", "-nosplash", "-nop4", "-nosound", "-NoShaderCompile",
               "-NoCrashDialog", "-stdout", "-FullStdOutLogOutput", "-NoLoadStartupPackages",
               "-NoAssetRegistryCache", "-NoZenAutoLaunch", "-ddc=NoZenLocalFallback",
               f"-abslog={job / 'ue.log'}", "-NoLogTimes", "-UTF8Output"]
    env = dict(os.environ, UE_SDKS_ROOT="", UE_DISABLE_AUTO_SDK="1")
    env["UE-LocalDataCachePath"] = str(job / "Cache")
    with (job / "commandlet.log").open("wb") as log:
        result = subprocess.run(command, cwd=job, stdout=log, stderr=subprocess.STDOUT,
                                env=env, timeout=600)
    if result.returncode or not (job / "exports/version.txt").exists():
        raise RuntimeError(f"UE export failed. See {job / 'commandlet.log'}")
    return job / "exports"


def digest(p):
    return sha256(p.read_bytes()).hexdigest()


def install_workshop(model, job):
    # The checked-in graph and rig match the pinned template. A different
    # skeleton requires an explicit review of joint paths and contact probes.
    for src, dst in (("manny.json", "assets/manny.json"), ("manny.humanoid.json", "rig.json")):
        if json.loads((model / src).read_bytes()) != json.loads((WORKSHOP / dst).read_bytes()):
            raise ValueError(f"Generated rig or animation graph differs from {dst}")
    target = WORKSHOP / "assets/manny.glb"
    if target.exists():
        if digest(target) == digest(model / "manny.glb"):
            return
        target.rename(job / "previous-manny.glb")
    try:
        shutil.copyfile(model / "manny.glb", target)
    except OSError:
        if (job / "previous-manny.glb").exists():
            (job / "previous-manny.glb").replace(target)
        raise


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run", type=Path, required=True)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--ue-root", type=Path)
    source.add_argument("--exports", type=Path, help="Reuse local GLB/TGA input for a repeat bake")
    parser.add_argument("--mannequins", type=Path, help="A local project's Characters/Mannequins directory")
    parser.add_argument("--ffmpeg", default="ffmpeg")
    parser.add_argument("--install", action="store_true", help="Activate local project assets")
    args = parser.parse_args()
    run = args.run.resolve(strict=True)
    if (run.parent != (ROOT / "build/runs").resolve() or not (run / "budget.json").is_file()
            or (run / ".finished").exists()):
        parser.error("Use an active run from tools/artifact_cleanup.py --new-run")
    if args.mannequins and not args.ue_root:
        parser.error("--mannequins requires --ue-root")
    job = Path(tempfile.mkdtemp(dir=run, prefix="mannequin-"))
    print(job, flush=True)
    if args.ue_root:
        ue = args.ue_root.resolve(strict=True)
        inputs = export(ue, (args.mannequins or ue / TEMPLATE).resolve(strict=True), job)
    else:
        inputs = args.exports.resolve(strict=True)
    model = job / "model"
    bake(inputs, model, args.ffmpeg)
    info = dict(mesh="SKM_Manny_Simple", source="Unreal Engine 5.8 Mannequins",
                credit="Epic Games, Inc.", inputSha256={p.name: digest(p) for p in sorted(inputs.iterdir())
                                                       if p.suffix in (".tga", ".glb")},
                outputSha256={p.name: digest(p) for p in sorted(model.iterdir())})
    write_json(job / "sources.json", info)
    for name, folder in SAMPLES.items():
        project(folder, model, job / name)
    if args.install:
        install_workshop(model, job)
        for name in SAMPLES:
            install_local(name, job / name)
        print("Installed private assets in local sample mounts and the workshop.")
    print("Manny SHA-256", digest(model / "manny.glb"))


if __name__ == "__main__":
    main()
