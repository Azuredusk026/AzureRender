"""Stage a fresh, isolated player trace using the two public workshop rigs."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess

from courier import PROJECT, add_markers
from fit_landing import fit, select


def read(path):
    return json.loads(path.read_bytes())


def save(path, value):
    with path.open("x", encoding="utf8") as file:
        json.dump(value, file, allow_nan=False, indent=2)


def fingerprint(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


OBSERVER = """
local gameplay = update
local elapsed, observed = 0, {}
function update(dt)
    gameplay(dt)
    elapsed = elapsed + dt
    local batch = self:take_animation_events()
    for _, event in ipairs(batch) do
        observed[#observed+1] = {elapsed, event[1], event[2], event[3], event[11], event[13], event[14]}
    end
    if #batch > 0 then self:write_save("motion-events", observed) end
end
"""


def stage(folder, model, route, fit_height=None, raw_model=None, sha256=None):
    assets = PROJECT / "assets"
    output = folder / "assets"
    output.mkdir(parents=True)
    level = read(assets / "worker.azurelevel")
    graph = read(assets / "worker.json")
    actor = next(n for n in level["nodes"] if n["id"] == "worker")
    filename_glb = model + ".glb"
    manifest = read(PROJECT / ("WORKER-SOURCES.json" if model == "worker" else "ASSET-SOURCES.json"))
    if raw_model is None and (fit_height is not None or sha256 is not None):
        raise ValueError("Provide the original unfitted GLB explicitly")
    mesh = raw_model if raw_model is not None else assets / filename_glb
    expected = sha256 if raw_model is not None else manifest["sha256"][filename_glb]
    if fingerprint(mesh) != expected or graph["inertialization"]["schemaVersion"] != 1:
        raise ValueError("Unexpected public model or graph")
    add_markers(graph, read(Path(__file__).with_name("courier.json")))
    for resource in level["resources"]:
        if resource["id"] == actor["resourceId"]:
            resource["asset"] = "assets:/" + filename_glb
        filename = resource["asset"].removeprefix("assets:/")
        if filename != Path(filename).name:
            raise ValueError("Expected project-local model names")
        if filename != filename_glb:
            scenery = Path(__file__).resolve().parents[2] / "projects/Core3CShowcase/assets"
            (output / filename).hardlink_to(scenery / filename)
        elif fit_height is None:
            (output / filename).hardlink_to(mesh)
    save(folder / "probe.azureproject", read(PROJECT / "probe-project.json"))
    save(output / "worker.azurelevel", level)
    save(output / "worker.json", graph)
    with (output / "actions.lua").open("x", encoding="utf8") as file:
        file.write((assets / "actions.lua").read_text(encoding="utf8") + OBSERVER)
    joints, soles = select(mesh, graph, read(PROJECT / "rig.json")["bones"])
    save(folder / "trace.json", dict(frameLimit=116, nodes=[dict(id=actor["id"], joints=list(joints.values()),
         vertices=soles["left"] + soles["right"])]))
    selection = dict(model=model, sha256=fingerprint(mesh), joints=joints, soles=soles)
    if fit_height is not None:
        content, report = fit(mesh.read_bytes(), selection, fit_height)
        with (output / filename_glb).open("xb") as file:
            file.write(content)
        save(folder / "fit.json", dict(plane=fit_height, output=fingerprint(output/filename_glb), clips=report))
    save(folder / "selection.json", selection)
    actions = [e for e in read(route)["actions"] if e["frame"] < 116]
    save(folder / "route.json", dict(schemaVersion=1, actions=actions))


def player(host, folder, capture):
    exe = host / "AzurePlayer.exe"
    env = dict(os.environ, AZURE_RENDER_POSE_TRACE=str(folder / "trace.json"),
               AZURERENDER_RESOURCE_ROOT=str(host), VK_LOADER_DRIVERS_SELECT="*nv-vk64*")
    args = [exe, "--project", folder/"probe.azureproject", "--resource-root", host,
            "--save-root", folder/"profile", "--headless", "--fixed-frame-step",
            "--capture-fps", "30", "--width", "960", "--height", "540",
            "--game-actions", folder/"route.json", "--runtime-report", folder/"runtime.json",
            "--gpu-timing-output", folder/"timing.json", "--set", "runtime.maxFrameRate=240"]
    if capture:
        (folder / "frames").mkdir()
        args.extend(["--capture-dir", folder/"frames", "--capture-frames", "116"])
    else:
        args.extend(["--smoke-frames", "116"])
    save(folder / "player.json", dict(exe=str(exe), sha256=fingerprint(exe)))
    with (folder / "player.log").open("xb") as log:
        subprocess.run(args, env=env, stdout=log, stderr=subprocess.STDOUT, check=True)
    report = read(folder / "runtime.json")
    if report["presentationErrors"] or report["scriptErrors"] or len(report["routeFrames"]) != 116:
        raise ValueError("Gameplay error or missing frames")
    print(folder, "pose frames", len((folder/"pose-frames.jsonl").read_bytes().splitlines()), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path)
    parser.add_argument("--host", type=Path, default=Path("build/ninja-msvc-release"))
    parser.add_argument("--route", type=Path, default=Path(__file__).with_name("player-route.json"))
    parser.add_argument("--model", choices=["worker", "courier"], required=True)
    parser.add_argument("--capture", action="store_true")
    parser.add_argument("--raw-model", type=Path, help="Original public GLB before contact fitting")
    parser.add_argument("--sha256", help="SHA-256 of that input")
    parser.add_argument("--fit-height", type=float, help="Model-space sole support plane in metres")
    args = parser.parse_args()
    directory = args.run.resolve() / args.model
    stage(directory, args.model, args.route, args.fit_height, args.raw_model, args.sha256)
    player(args.host.resolve(), directory, args.capture)
