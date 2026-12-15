"""Exercise real Lua script bindings with an isolated project, UI and save store."""

import argparse
import json
import os
from pathlib import Path
import stat
import subprocess
import uuid

from .room_graphics_probe import ENGINE, compile_probe, prepare_preview, sha
from .room_graphics_store import snapshot
from .room_parity_audit import load, require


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


def exercise(installation, build, run):
    require(run == run.resolve() and run.parent == ENGINE / "build/runs" and "-room-c45-binding-" in run.name
            and run.stat().st_file_attributes & stat.FILE_ATTRIBUTE_COMPRESSED, "Expected compressed test run")
    budget = load(run / "budget.json")
    require(budget["allowed"] and 0 < budget["plannedBytes"] <= 24 * 1024**2, "Missing binding test budget")
    token = uuid.uuid4().hex
    project_id = "c45-" + token
    output = run / ("bind-" + token)
    project, controller, font = prepare_preview(installation, build, output)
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
    compile_probe(build, output, env, source=source, target="AzureScriptRuntimeTests")
    env["PATH"] = str(build) + os.pathsep + env["PATH"]
    exe = output / "probe.exe"
    files = [exe, script, config, output / "preview.rml", source, Path(__file__)]
    files += [source.with_name("room_graphics_" + name + ".py") for name in ("options", "probe", "store")]
    files += [build / name for name in ("AzureProjectRuntime.lib", "AzureLuaScripting.lib", "AzureScriptingHost.lib",
                                        "AzureRuntime.lib", "rmlui.dll", "lua.dll")]
    report = dict(project=project_id, profile=str(profile), gpu=False, requestObserver="test-only ui_text",
                  storage="ProjectSaveStore", inputs={file.name: sha(file) for file in files}, processes=[])
    directory = profile / ("project-" + project_id.encode().hex())
    target = directory / "save-room-graphics-options.json"
    previous = vsync = None
    for mode, writes, drags, scale in (("create", 9, 5, 75), ("reopen", 0, 0, 75), ("reject", 0, 1, 75),
                                      ("after-reject", 0, 0, 75), ("recover", 1, 1, 50), ("final", 0, 0, 50)):
        with (output / (mode + ".log")).open("wb") as log:
            proc = subprocess.run([str(exe), mode, str(font)], cwd=output, env=env, timeout=12, check=True,
                                  stdout=subprocess.PIPE, stderr=log)
        row = json.loads(proc.stdout)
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
    args = parser.parse_args()
    exercise(args.installation.resolve(), args.build.resolve(), args.run.absolute())
