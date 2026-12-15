"""Replay recorded range input through the Room preview and the Windows ProjectSaveStore."""

import argparse
import json
import os
from pathlib import Path
import subprocess
import uuid

from .room_graphics_options import assemble_preview
from .room_graphics_probe import ENGINE, check_layout, compile_probe, sha
from .room_parity_audit import checked, load, require


EXERCISE = """
local state = {mode=0, resolution=3, locale=3, vsync=false, alwaysOnTop=false,
               activeFrameRate=60, inactiveFrameRate=24}
local node = {
    get=function(_, c, key) return state[key] end,
    set=function(_, c, key, value) state[key]=value end
}
local action, fields, labels = nil, {}, {}
local slider = "settings-scale-percent"
self = {
    find=function(_, name) assert(name=="room-display-window"); return node end,
    pressed=function(_, name) return action==name end,
    ui_class=function() end, ui_visible=function() end, ui_focus=function() end,
    ui_text=function(_, name, value) labels[name]=value end,
    ui_value=function(_, name) return fields[name] end,
    ui_set_value=function(_, name, value) fields[name]=value end,
    read_save=function(_, name) return storeCall(name) end,
    try_write_save=function(_, name, value) return storeCall(name, value) end
}
local function press(name)
    action=name
    update()
    action=nil
end
local function expect(q, scale)
    local value=graphicsRequest()
    assert(value.quality==q and value["render.scalePercent"]==scale)
    assert(tonumber(fields[slider])==scale and labels["settings-scale-value"]==scale .. "%")
end
local function drag(index)
    local previous=graphicsRequest()["render.scalePercent"]
    local row=drags[index]
    for _,number in ipairs(row[1]) do
        fields[slider]=string.format("%.6f",number)
        update()
        assert(labels["settings-scale-value"]==number .. "%")
        assert(graphicsRequest()["render.scalePercent"]==previous)
    end
    press(row[2])
end
init()
press("display-toggle")
press("settings-tab-graphics")
if phase=="create" then
    expect("high",100)
    for _,level in ipairs({"low","medium","high"}) do
        press("settings-quality-" .. level)
        expect(level,100)
    end
    for i,number in ipairs({35,50,75,100}) do
        drag(i)
        expect("high",number)
    end
    press("settings-quality-medium")
    drag(3)
    expect("medium",75)
elseif phase=="reject" then
    expect("medium",75)
    drag(1)
    expect("medium",75)
    assert(labels["display-status"]=="Could not save display settings.")
elseif phase=="recover" then
    expect("medium",75)
    drag(2)
    expect("medium",50)
elseif phase=="reopen" or phase=="after-reject" or phase=="final" then
    local saved=phase=="final" and 50 or 75
    expect("medium",saved)
    press("settings-quality-medium")
    press("settings-scale-commit")
    press("settings-tab-general")
    press("settings-tab-graphics")
    expect("medium",saved)
else
    error("Unknown test phase")
end
press("settings-close")
"""


def snapshot(path):
    info = path.stat()
    require(path.resolve() == path and info.st_nlink == 1, "Linked test save")
    return dict(sha256=sha(path), fileId=str(info.st_ino), modifiedNs=info.st_mtime_ns, data=load(path))


def simulate(installation, build, run, events):
    require(run == run.resolve() and run.parent == ENGINE / "build/runs" and
            (run / "budget.json").is_file() and "-room-c44-store-" in run.name, "Expected isolated store run")
    checked(events, "08da784b564e303be312be63201927776a679224f02bc5aa64752fe414708619")
    capture = load(events)
    sample = capture["layouts"]["1280x720-1"]
    check_layout(sample, 1280, 720)
    rows = []
    for drag in sample["drags"]:
        values = ",".join(str(int(x)) for x in drag["steps"])
        rows.append('{{' + values + '},"settings-scale-commit"}')
    receipt = installation / "rollback/approval-6850.json"
    checked(receipt, "1246c40990bc5db6647500b285f6009c0a3d5c54a9c06581aa43398dfda462a4")
    index = installation / "installation.json"
    checked(index, load(receipt)["installationSHA256"])
    spec = load(index)
    root = Path(spec["root"])
    room = root / "session" / ("room-" + spec["project"])
    entry, doc, lua = room / "project.azureproject", room / "assets/timer.rml", room / "assets/display.lua"
    for path in (entry, doc, lua):
        checked(path, spec["files"][path.relative_to(root).as_posix()])
    for name in ("lua.dll", "AzureRuntime.lib"):
        checked(build / name, capture["inputs"][name])
    options = Path(__file__).with_name("room_graphics_options.py")
    checked(options, capture["inputs"][options.name])
    _, _, program = assemble_preview(load(entry), doc.read_text(encoding="utf8"), lua.read_text(encoding="utf8"))
    token = uuid.uuid4().hex
    output = run / ("store-" + token)
    output.mkdir()
    profile = output / "test-profile"
    profile.mkdir()
    project = "c44-" + token
    directory = profile / ("project-" + project.encode().hex())
    target = directory / "save-room-graphics-options.json"
    exercise = output / "exercise.lua"
    exercise.write_text(program + "\nlocal drags={" + ",".join(rows) + "}\n" + EXERCISE, encoding="utf8")
    env = dict(os.environ, TEMP=str(output), TMP=str(output))
    source = Path(__file__).with_suffix(".cpp")
    compile_probe(build, output, env, source=source)
    env["PATH"] = str(build) + os.pathsep + env["PATH"]
    exe = output / "probe.exe"
    report = dict(profile=str(profile), project=project, sourceDispatch=7800,
                  sha256={p.name: sha(p) for p in (exe, exercise, source, Path(__file__), events, options,
                                                    build / "AzureRuntime.lib", build / "lua.dll")},
                  processes=[])
    initial = [[1, quality, 100] for quality in (0, 1, 2)]
    initial += [[1, 2, scale] for scale in (35, 50, 75, 100)] + [[1, 1, 100], [1, 1, 75]]
    previous = None
    for mode in ("create", "reopen", "reject", "after-reject", "recover", "final"):
        child = subprocess.run([str(exe), mode], cwd=output, env=env, stdout=subprocess.PIPE,
                               stderr=subprocess.PIPE, timeout=5)
        (output / (mode + ".log")).write_bytes(child.stderr)
        child.check_returncode()
        data = json.loads(child.stdout)
        current = snapshot(target)
        require(list(profile.iterdir()) == [directory] and
                {p.name for p in directory.iterdir()} == {target.name, ".save-room-graphics-options.lock"},
                "Unexpected project or staging files")
        require(data["project"] == project and data["mode"] == mode, "Wrong process identity")
        require(data["before"] == (previous["data"]["payload"] if previous else None), "Reopen mismatch")
        expected = initial if mode == "create" else ([[1, 1, 50]] if mode == "recover" else [])
        require(data["writes"] == expected and data["attempts"] == len(expected) + (mode == "reject"),
                "Unexpected store writes")
        require(data["win32Error"] == (32 if mode == "reject" else 0), "Unexpected sharing result")
        require(current["data"] == dict(schemaVersion=1, payload=data["after"]), "Disk readback mismatch")
        if not expected:
            require(current == previous, "File changed without a successful commit")
        previous = current
        report["processes"].append(dict(data, snapshot=current))
    report["passed"] = True
    (output / "store.json").write_text(json.dumps(report, indent=2), encoding="utf8")
    print(output / "store.json")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("installation", "build", "run", "events"):
        parser.add_argument("--" + name, type=Path, required=True)
    opts = parser.parse_args()
    simulate(opts.installation.resolve(), opts.build.resolve(), opts.run.absolute(), opts.events.resolve())
