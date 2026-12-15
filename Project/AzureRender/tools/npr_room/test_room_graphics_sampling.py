"""Verify saved scale publication in Lua with an in-memory component and save service."""

import argparse
from copy import deepcopy
import gzip
import hashlib
import json
import os
from pathlib import Path
import re
import stat
import subprocess
import unittest
import uuid

from .room_graphics_options import CONTROLLER
from .room_graphics_probe import BRIDGE, ENGINE, check_layout, prepare_preview
from .room_graphics_sampling import (PRESENTATION, SAMPLING, WINDOW, assemble_sampling_preview,
                                     attach_sampling, initialize_panel_before_input, sampling_controller)
from .room_parity_audit import Script, checked, load, require, run_lua
from .test_room_graphics_options import inspect_preview


# Verify the order of calls as well as the final value. The fixture refuses
# any setter with an uncommitted value, a different key or a redundant update.
EXERCISE = """
local componentName, slot = "azure.scene-sampling", "room-graphics-options"
local slider = "settings-scale-percent"
local state = {mode=0, resolution=3, locale=3, vsync=false, alwaysOnTop=false,
               activeFrameRate=60, inactiveFrameRate=24}
local fields, labels, action, saved, denied = {}, {}, nil, nil, false
local attempts, sets, effectiveRequest, present = 0, 0, 100, true
local node = {
    has=function(_, c) assert(c==componentName); return present end,
    get=function(_, c, key)
        if c==componentName then assert(present and key=="scalePercent"); return effectiveRequest end
        assert(c=="azure.window-presentation")
        return state[key]
    end,
    set=function(_, c, key, value)
        if c==componentName then
            assert(present and key=="scalePercent" and not denied)
            assert(saved[1]==1 and saved[3]==value and value~=effectiveRequest)
            assert(value>=35 and value<=100 and value%1==0)
            sets, effectiveRequest = sets+1, value
        else
            assert(c=="azure.window-presentation")
            state[key]=value
        end
    end
}
self = {
    find=function(_, n) assert(n=="room-display-window"); return node end,
    pressed=function(_, n) return n==action end,
    ui_class=function() end, ui_visible=function() end, ui_focus=function() end,
    ui_text=function(_, n, v) labels[n]=v end,
    ui_set_value=function(_, n, v) fields[n]=v end,
    ui_value=function(_, n) return fields[n] end,
    read_save=function(_, n)
        if n==slot then return saved end
        if n=="room-vsync" then return {1, state.vsync} end
    end,
    try_write_save=function(_, n, v)
        assert(n==slot)
        attempts=attempts+1
        if denied then return false end
        saved={table.unpack(v)}
        return true
    end
}
local function press(key)
    action=assert(bindings[key], key)
    update()
    action=nil
end
local function reopen()
    local before=attempts
    init()
    press("display-toggle")
    press("settings-tab-graphics")
    assert(attempts==before)
end
local function check(q, scale)
    local request = graphicsRequest()
    assert(request.quality==({"low","medium","high"})[q+1])
    assert(request["render.scalePercent"]==scale and request.vsync==state.vsync)
    assert(tonumber(fields[slider])==scale and labels["settings-scale-value"]==scale.."%")
end
reopen()
check(2,100)
assert(sets==0 and effectiveRequest==100)
for _,bad in ipairs({{1,0,34},{1,2,101},{1,2,50.5},{1,2,"75"},{1,0},{1,2,50,0},
                      {1,3,40},{1,-1,50},{1,0.5,60},{2,0,80}}) do
    saved, effectiveRequest = bad, 63
    reopen()
    check(2,100)
    assert(sets==0 and effectiveRequest==63)
end
press("settings-quality-low")
assert(attempts==0 and sets==0 and saved[1]==2)
saved, present = {1,1,75}, false
reopen()
check(1,75)
fields[slider]="50"
press(slider)
check(1,50)
assert(sets==0 and effectiveRequest==63)
present=true
local combinations=0
for _,sync in ipairs({false,true}) do
    state.vsync=sync
    for scale=35,100 do
        for quality=0,2 do
            local other=scale==100 and 35 or scale+1
            saved, effectiveRequest = {1,quality,scale}, other
            local count, writes=sets, attempts
            reopen()
            check(quality,scale)
            assert(sets==count+1 and effectiveRequest==scale)
            reopen()
            assert(sets==count+1 and attempts==writes)
            fields[slider]=tostring(other)
            update()
            assert(sets==count+1 and effectiveRequest==scale and attempts==writes)
            assert(labels["settings-scale-value"]==other.."%")
            denied=true
            press(slider)
            check(quality,scale)
            assert(attempts==writes+1 and sets==count+1 and saved[3]==scale and effectiveRequest==scale)
            denied=false
            fields[slider]=tostring(other)
            press(slider)
            check(quality,other)
            assert(attempts==writes+2 and sets==count+2 and effectiveRequest==other)
            press(slider)
            assert(attempts==writes+2 and sets==count+2)
            local nextQuality=(quality+1)%3
            press("settings-quality-"..({"low","medium","high"})[nextQuality+1])
            check(nextQuality,other)
            assert(attempts==writes+3 and sets==count+2 and effectiveRequest==other)
            combinations=combinations+1
        end
    end
end
assert(combinations==396 and sets==792)
saved, effectiveRequest, state.vsync = nil, 100, true
reopen()
local points=0
for _,row in ipairs(traces) do
    local q,target,steps,reject=row[1],row[2],row[3],row[4]
    if saved then assert(saved[2]==q and saved[3]==effectiveRequest) end
    local before, old, count=attempts, effectiveRequest, sets
    for _,value in ipairs(steps) do
        fields[slider]=tostring(value)
        update()
        assert(attempts==before and effectiveRequest==old and sets==count)
        assert(labels["settings-scale-value"]==value.."%")
        points=points+1
    end
    denied=reject
    press(slider)
    denied=false
    local result=reject and old or target
    check(q,result)
    assert(attempts==before+1 and sets==count+(reject and 0 or 1) and effectiveRequest==result)
    effectiveRequest=100
    reopen()
    check(q,result)
    assert(effectiveRequest==result)
    if target==100 then press("settings-quality-medium") end
end
assert(points==70 and effectiveRequest==50)
"""


# Replay the host's ordering: init effects are committed on the next beginFrame,
# but the first update and subsequent UI effects execute immediately.
PANEL_ORDER = """
local staged, panel, inInit = {}, nil, false
self.ui_visible=function(_, name, visible)
    if name~="display-panel" then return end
    if inInit then table.insert(staged, visible) else panel=visible end
end
local function start(early)
    inInit=true
    init()
    inInit=false
    if early then press("display-toggle") else update() end
    local first = panel
    for _,v in ipairs(staged) do panel=v end
    staged={}
    update()
    return first,panel
end
local first,second=start(true)
assert(first and second==expectOpen)
local default,restored=start(false)
assert(not restored)
if expectOpen then assert(default==false) end
press("display-toggle")
assert(panel)
press("settings-tab-general")
press("settings-tab-graphics")
check(1,50)
press("settings-close")
assert(not panel)
"""


def drag_traces(events):
    checked(events, "c2b1253eb6597e45918cb7e6ebdf094ac872e74279570446cadfb2e20f561bbb")
    rows = []
    for process in load(events)["processes"]:
        for drag in process["drags"]:
            steps = drag["steps"]
            reject = "true" if process["mode"] == "reject" else "false"
            rows.append("{%d,%d,{%s},%s}" % (drag["previous"][1], steps[-1], ",".join(map(str, steps)), reject))
    require(len(rows) == 7, "Unexpected drag count")
    return "local traces={" + ",".join(rows) + "}"


def exercise(installation, events):
    receipt = installation / "rollback/approval-6850.json"
    checked(receipt, "1246c40990bc5db6647500b285f6009c0a3d5c54a9c06581aa43398dfda462a4")
    index = installation / "installation.json"
    checked(index, load(receipt)["installationSHA256"])
    data = load(index)
    root = Path(data["root"])
    room = root / "session" / ("room-" + data["project"])
    library = root / "session/runtime/bin/lua.dll"
    rml, script = room / "assets/timer.rml", room / "assets/display.lua"
    level, entry = room / "assets/room.azurelevel", room / "project.azureproject"
    hashes = {p.name: checked(p, data["files"][p.relative_to(root).as_posix()])
              for p in (library, rml, script, level, entry)}
    preview, scene, markup, program = assemble_sampling_preview(
        load(entry), load(level), rml.read_text(encoding="utf8"), script.read_text(encoding="utf8"))
    window = next(node for node in scene["nodes"] if node["id"] == WINDOW)
    actions = preview["runtime"]["input"]
    bindings = inspect_preview(markup, actions)
    require(set(bindings.values()) <= actions.keys(), "Unbound input")
    table = ",".join(f'["{k}"]="{v}"' for k, v in bindings.items())
    trace = drag_traces(events)
    fixture = "\nlocal bindings={" + table + "}\n" + trace + "\n" + EXERCISE
    for candidate, visible in ((program, "false"), (initialize_panel_before_input(program), "true")):
        run_lua(library, [Script(candidate + fixture + "\nlocal expectOpen=" + visible + "\n" + PANEL_ORDER)])
    return dict(stage="Lua protocol with simulated ECS and store", base=6850, inputs=hashes,
                sourceDispatch=7834, entity=WINDOW, component=window["components"][SAMPLING],
                scriptSHA256=hashlib.sha256(program.encode()).hexdigest(),
                combinations=198, vsyncStates=2, matrixReloads=396, matrixRejections=396, matrixCommits=396,
                malformedSnapshots=10, dragSteps=70, hostComponentVerified=False,
                explicitOverrideVerified=False, actualRenderVerified=False)


class SamplingTest(unittest.TestCase):
    def setUp(self):
        self.level = {"nodes": [{"id": WINDOW, "components": {PRESENTATION: {
            "type": PRESENTATION, "version": 1, "data": {"screenSleepMode": 1}}}}, {"id": "other"}]}

    def test_detached(self):
        original = deepcopy(self.level)
        candidate = attach_sampling(self.level)
        self.assertEqual(self.level, original)
        component = candidate["nodes"][0]["components"].pop(SAMPLING)
        self.assertEqual(component, {"type": SAMPLING, "version": 1, "data": {"scalePercent": 100}})
        self.assertEqual(candidate, original)

    def test_ambiguous_or_incompatible(self):
        node = self.level["nodes"][0]
        duplicate = attach_sampling(self.level)
        other = deepcopy(duplicate)
        other["nodes"][1]["components"] = {SAMPLING: other["nodes"][0]["components"].pop(SAMPLING)}
        for invalid in ({}, {"nodes": [node, node]}, {"nodes": [{"id": WINDOW}]}, duplicate, other):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                attach_sampling(invalid)

    def test_reject_script_drift(self):
        for invalid in ("", CONTROLLER * 2, CONTROLLER.replace("persist(", "store(")):
            with self.assertRaises(ValueError):
                sampling_controller(invalid)

    def test_first_step_reset_precedes_input(self):
        source = ('function init()\n    self:ui_visible("display-panel", false)\nend\n'
                  'function update()\n    local value = current()\nend')
        result = initialize_panel_before_input(source)
        self.assertLess(result.index("function update()"), result.index("self:ui_visible"))
        self.assertLess(result.index("resetPanel = false"), result.index("local value = current()"))
        with self.assertRaises(ValueError):
            initialize_panel_before_input(result)


def check_fonts(installation, events, build, run):
    """Compare path lengths with one measured GameUi binary and identical RML."""
    require(run == run.resolve() and run.parent == ENGINE / "build/runs" and "-room-c46-sampling-" in run.name
            and run.stat().st_file_attributes & stat.FILE_ATTRIBUTE_COMPRESSED
            and load(run / "budget.json")["allowed"], "Expected compressed test run")
    checked(events, "c2b1253eb6597e45918cb7e6ebdf094ac872e74279570446cadfb2e20f561bbb")
    prior = events.parent.parent / "layout/result.json"
    checked(prior, "33ce074dfd41c0c2a839374438976fd4a8d2f74ec85e6a4b7429e12bf0ca4800")
    reference = load(prior)
    inputs = reference["inputs"]
    exe = prior.parent / "probe.exe"
    checked(exe, inputs[exe.name])
    for name in ("rmlui.dll", "lua.dll"):
        checked(build / name, inputs[name])
    report = dict(executable=inputs[exe.name], sourceDispatch=7838, gpu=False, cases={})
    token = uuid.uuid4().hex
    for case, leaf in (("long", "bind-" + token), ("short", "f" + token[:5])):
        output = run / leaf
        _, controller, font = prepare_preview(installation, build, output)
        rml = output / "preview.rml"
        lua = output / "preview.lua"
        lua.write_text(controller + "\n" + BRIDGE, encoding="utf8")
        for path in (rml, lua):
            checked(path, inputs[path.name])
        paths = set(re.findall(r'@font-face [^\n]*?src: "([^"]+)"', rml.read_text(encoding="utf8")))
        lengths = {Path(p).name: len(str(output / p)) for p in paths}
        require(len(lengths) == 6, "Unexpected font count")
        env = dict(os.environ, TEMP=str(output), TMP=str(output))
        env["PATH"] = str(build) + os.pathsep + env["PATH"]
        proc = subprocess.run([str(exe), str(font), "1280", "720", "1"], env=env, cwd=output,
                              timeout=12, capture_output=True)
        lines = proc.stderr.splitlines()
        layout = json.loads(proc.stdout)
        report["cases"][case] = dict(directory=leaf, lengths=lengths, exitCode=proc.returncode,
                                     warnings=sum(b"[warning][game-ui]" in line for line in lines),
                                     failedFaces=sum(b"Failed to load font face" in line for line in lines),
                                     stderrSHA256=hashlib.sha256(proc.stderr).hexdigest(),
                                     matchesLayout=layout == reference["layouts"]["1280x720-1"])
        (output / "stderr.gz").write_bytes(gzip.compress(proc.stderr))
        if case == "short":
            proc.check_returncode()
            check_layout(layout, 1280, 720)
            require(not lines and report["cases"][case]["matchesLayout"], "Short path UI regression")
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--installation", type=Path, required=True)
    parser.add_argument("--events", type=Path, required=True)
    parser.add_argument("--font-run", type=Path)
    parser.add_argument("--build", type=Path)
    args = parser.parse_args()
    if bool(args.font_run) != bool(args.build):
        parser.error("--font-run and --build must be paired")
    result = (check_fonts(args.installation, args.events, args.build.resolve(), args.font_run.absolute())
              if args.font_run else exercise(args.installation, args.events))
    print(json.dumps(result, indent=2))
