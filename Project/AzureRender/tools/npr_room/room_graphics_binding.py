"""Exercise real Lua script bindings with an isolated project, UI and save store."""

import argparse
from itertools import groupby
import json
import os
from pathlib import Path
import re
import stat
import subprocess
import uuid

from .room_graphics_probe import ENGINE, compile_probe, prepare_preview, sha
from .room_graphics_sampling import SAMPLING, WINDOW, attach_sampling, sampling_controller
from .room_graphics_store import snapshot
from .room_parity_audit import checked, load, require


# Both probe-* messages are intercepted in the test's UI handler. They report
# controller intent and persistence outcomes, never a renderer acknowledgement.
OBSERVE = """
local save, step = persist, update
persist = function(key, value)
    local result = save(key, value)
    if key == graphicsSlot then self:ui_text("probe-result", tostring(result)) end
    return result
end
function update(dt)
    step(dt)
    local value = graphicsRequest()
    self:ui_text("probe-request", string.format("%s/%d/%d", value.quality,
        value["render.scalePercent"], value.vsync and 1 or 0))
end
"""


def compile_sampling(host, output, env, source):
    """Replace just the entry point of the digest-locked, isolated player."""
    pins = {
        "registration.json": "9b580690be774a7b33bdc99b71ff848d4879d5cdad5bf6865a2e061158ee7566",
        "objects.json": "2076517fb8d55d50023644da5ac7a7d4a94ca20b77bc9ef79aad753ac7c6e0ce",
        "handoff.json": "3cccc15b9a2e9c4c45494d5f624a457c8a651af2df3373928b78d747129d3da9",
    }
    for name, digest in pins.items():
        checked(host / name, digest)
    registration = load(host / "registration.json")
    handoff = load(host / "handoff.json")
    prior = load(host / "objects.json")
    require(Path(handoff["run"]) == host and handoff["approval"] == "isolated", "Wrong host")
    for key in ("objects", "order", "libraries", "librarySha", "headers", "contract", "sourceRoot", "base"):
        require(handoff[key] == prior[key], "Host handoff mismatch: " + key)
    checked(Path(handoff["program"]), handoff["sha256"])
    for field in ("receipt", "headers", "librarySha"):
        for path, digest in handoff[field].items():
            checked(Path(path), digest)
    plan = load(host / "compile.json")
    require(registration["units"] == plan["units"] and plan["pinned"] == handoff["base"], "Wrong source plan")
    for name, digest in plan["sources"].items():
        checked(Path(handoff["sourceRoot"]) / name, digest)
    require({str(host / name): entry["candidate"] for name, entry in registration["headers"].items()}
            == handoff["headers"] and len(handoff["headers"]) == 2, "Generated header mismatch")
    order = handoff["order"]
    objects = handoff["objects"]
    fresh = {str(host / obj) for obj in registration["units"].values()}
    require(len(objects) == len(order) == 197 and set(order) == objects.keys() and len(fresh) == 36
            and fresh == {p for p, item in objects.items() if item["fresh"]}
            and Path(order[0]) == host / "obj/main.cpp.obj", "Wrong object overlay")
    for path in order:
        checked(Path(path), objects[path]["sha256"])
    libraries = handoff["libraries"]
    require({p for p in libraries if Path(p).is_absolute()} == handoff["librarySha"].keys(), "Unpinned library")

    # Use the exact compiler, definitions and include ordering of ScriptBindingHost.
    ninja = (host / "build.ninja").read_text(encoding="utf8")
    compiler = Path(re.search(r"([A-Za-z]:\\[^\n]+?\\cl\.exe) ", ninja)[1])
    unit = ninja.split("build obj/ScriptBindingHost.cpp.obj:", 1)[1].split("\n\n", 1)[0]
    flags = [re.search(r"^  " + key + r" = (.+)$", unit, re.M)[1] for key in ("DEFINES", "INCLUDES", "FLAGS")]
    require(str(host / "candidate/src") in flags[1] and str(host / "generated") in flags[1], "Host headers missing")
    vcvars = compiler.parents[6] / "Auxiliary/Build/vcvars64.bat"
    setup = subprocess.check_output(f'call "{vcvars}" >nul && set', shell=True, cwd=output, env=env)
    for line in setup.decode("mbcs").splitlines():
        key, sep, value = line.partition("=")
        if key and sep:
            env[key.upper()] = value
    for key in ("CL", "_CL_", "LINK", "_LINK_"):
        env.pop(key, None)
    (output / "compile.rsp").write_text("\n".join(flags), encoding="mbcs")
    (output / "link.rsp").write_text("\n".join(f'"{p}"' for p in order[1:] + libraries), encoding="mbcs")
    with (output / "build.log").open("wb") as log:
        for args in ([compiler, "/nologo", "/TP", "@compile.rsp", "/DROOM_TEST_SAMPLING", "/c", source, "/Fotest.obj"],
                     [compiler.with_name("link.exe"), "/nologo", "/machine:x64", "/INCREMENTAL:NO",
                      "/subsystem:console", "/out:probe.exe", "test.obj", "@link.rsp"]):
            subprocess.run(args, cwd=output, env=env, check=True, timeout=48, stdout=log, stderr=subprocess.STDOUT)
    return dict(pins=pins, player=handoff["sha256"], replacedEntry=order[0], checkedObjects=197,
                rebuiltLinked=len(fresh) - 1, reusedLinked=len(objects) - len(fresh),
                generated=handoff["headers"], checkedSources=len(plan["sources"]))


def exercise(installation, build, run, host=None):
    sampling = host is not None
    tag = "-room-c46-sampling-" if sampling else "-room-c45-binding-"
    require(run == run.resolve() and run.parent == ENGINE / "build/runs" and tag in run.name
            and run.stat().st_file_attributes & stat.FILE_ATTRIBUTE_COMPRESSED, "Expected compressed test run")
    budget = load(run / "budget.json")
    limit = 27 if sampling else 24
    require(budget["allowed"] and 0 < budget["plannedBytes"] <= limit * 1024**2, "Missing binding test budget")
    token = uuid.uuid4().hex
    project_id = ("c46-" if sampling else "c45-") + token
    output = run / ("s" + token[:5] if sampling else "bind-" + token)
    project, controller, font = prepare_preview(installation, build, output)
    if sampling:
        spec = load(installation / "installation.json")
        root = Path(spec["root"])
        level = root / "session" / ("room-" + spec["project"]) / "assets/room.azurelevel"
        checked(level, spec["files"][level.relative_to(root).as_posix()])
        scene = attach_sampling(load(level))
        node = next(item for item in scene["nodes"] if item["id"] == WINDOW)
        (output / "window.json").write_text(json.dumps(node["components"]), encoding="utf8")
        controller = sampling_controller(controller)
    require(project_id != project["id"] and project["runtime"]["systems"] == [], "Unexpected project configuration")
    profile = output / "test-profile"
    profile.mkdir()
    assets = output / "assets"
    assets.mkdir()
    script = assets / "display.lua"
    script.write_text(controller + "\n" + OBSERVE, encoding="utf8")
    config = output / "input.json"
    config.write_text(json.dumps(project["runtime"]), encoding="utf8")
    env = dict(os.environ, TEMP=str(output), TMP=str(output))
    source = Path(__file__).with_suffix(".cpp")
    if sampling:
        host_info = compile_sampling(host, output, env, source)
    else:
        compile_probe(build, output, env, source=source, target="AzureScriptRuntimeTests")
    env["PATH"] = str(build) + os.pathsep + env["PATH"]
    exe = output / "probe.exe"
    files = [exe, script, config, output / "preview.rml", source, Path(__file__)]
    if sampling:
        files += [output / "window.json", source.with_name("room_graphics_sampling.py")]
    files += [source.with_name("room_graphics_" + name + ".py") for name in ("options", "probe", "store")]
    files += [build / "rmlui.dll", build / "lua.dll"]
    if sampling:
        files += [output / "compile.rsp", output / "link.rsp"]
    else:
        files += [build / name for name in ("AzureProjectRuntime.lib", "AzureLuaScripting.lib",
                                            "AzureScriptingHost.lib", "AzureRuntime.lib")]
    report = dict(project=project_id, profile=str(profile), gpu=False, requestObserver="test-only ui_text",
                  storage="ProjectSaveStore", inputs={file.name: sha(file) for file in files}, processes=[])
    if sampling:
        report["host"] = host_info
    directory = profile / ("project-" + project_id.encode().hex())
    target = directory / "save-room-graphics-options.json"
    previous = vsync = None
    cases = [("create", 9, 5, 75), ("reopen", 0, 0, 75), ("reject", 0, 1, 75),
             ("after-reject", 0, 0, 75), ("recover", 1, 1, 50), ("final", 0, 0, 50)]
    if sampling:
        (output / "invalid-profile").mkdir()
        cases.append(("invalid", 0, 0, 100))
    for mode, writes, drags, scale in cases:
        stderr = output / (mode + ".log")
        argv = [str(exe), mode, str(font)] + ([token] if sampling else [])
        with stderr.open("wb") as log:
            proc = subprocess.run(argv, cwd=output, env=env, timeout=12, check=True,
                                  stdout=subprocess.PIPE, stderr=log)
        row = json.loads(proc.stdout)
        if sampling:
            row["uiWarnings"] = stderr.read_bytes().count(b"[warning][game-ui]")
            require(not stderr.stat().st_size, "Unexpected UI or runtime diagnostics")
            require(row["component"]["type"] == SAMPLING and row["initial"]["data"]["scalePercent"] == 100,
                    "Unexpected component metadata")
            transitions = [value for value, _ in groupby(row["scaleByStep"])]
            expected = {"create": [100, 35, 50, 75, 100, 75], "recover": [75, 50]}.get(mode, [scale])
            require(transitions == expected, "Unexpected ECS scale transition")
            require(row["scaleByStep"] == row["resolvedByStep"] and row["explicit"] == [100, 42]
                    and row["removed"] == 63 and row["reinstalled"] == 100, "Host scale lifecycle mismatch")
            if mode == "invalid":
                invalid = project_id + "-invalid"
                bad_dir = output / "invalid-profile" / ("project-" + invalid.encode().hex())
                bad = snapshot(bad_dir / target.name)
                require(row["mode"] == mode and row["project"] == invalid and row["before"] == row["after"]
                        == bad["data"]["payload"] == [1, 1, 34] and row["diagnostics"] == 0 and not row["writes"]
                        and snapshot(target) == previous and snapshot(directory / "save-room-vsync.json") == vsync,
                        "Invalid save isolation failure")
                report["invalid"] = dict(row, snapshot=bad)
                continue
        current = snapshot(target)
        sync = snapshot(directory / "save-room-vsync.json")
        require(row["mode"] == mode and row["project"] == project_id, "Wrong test project")
        require(row["before"] == (previous["data"]["payload"] if previous else None), "Wrong startup value")
        require(row["after"] == [1, 1, scale] and current["data"] == dict(schemaVersion=1, payload=row["after"]),
                "Wrong graphics readback")
        require(row["vsync"] == [1, True] and sync["data"] == dict(schemaVersion=1, payload=row["vsync"])
                and (not vsync or vsync == sync), "Vsync changed")
        require(row["writes"] == (["false"] if mode == "reject" else ["true"] * writes)
                and len(row["drags"]) == drags and row["diagnostics"] == 0, "Unexpected callback result")
        require(writes or previous == current, "File changed without successful submission")
        require(list(profile.iterdir()) == [directory] and {p.name for p in directory.iterdir()} ==
                {prefix + name + suffix for name in ("room-graphics-options", "room-vsync")
                 for prefix, suffix in (("save-", ".json"), (".save-", ".lock"))}, "Unexpected profile files")
        report["processes"].append(dict(row, snapshot=current, syncSnapshot=sync))
        previous, vsync = current, sync
    report["passed"] = True
    (output / "binding.json").write_text(json.dumps(report, indent=2), encoding="utf8")
    print(output / "binding.json")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ("installation", "build", "run"):
        parser.add_argument("--" + option, type=Path, required=True)
    parser.add_argument("--host", type=Path)
    args = parser.parse_args()
    exercise(args.installation.resolve(), args.build.resolve(), args.run.absolute(),
             args.host.resolve() if args.host else None)
