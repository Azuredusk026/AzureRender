"""Unit tests and an opt-in, memory-only check against the local 6850 controller."""

import argparse
from copy import deepcopy
import hashlib
import json
from pathlib import Path
import unittest

from tools.npr_room.room_graphics_options import ACTIONS, COMMIT, LABELS, QUALITY_ACTIONS, SCALE_ID, assemble_preview
from tools.npr_room.room_parity_audit import Controls, Script, checked, load, require, run_lua


class PreviewControls(Controls):
    def __init__(self):
        super().__init__()
        self.scale = None

    def handle_starttag(self, tag, attrs):
        values = dict(attrs)
        if values.get("id") == SCALE_ID:
            require(tag == "input" and self.scale is None, "Duplicate or invalid range")
            require(values.get("data-action") == values.get("data-action-on-blur") == COMMIT, "Missing commit")
            self.bindings[SCALE_ID] = COMMIT
            self.scale = [values.get(k) for k in ("type", "min", "max", "step", "value")]
        else:
            super().handle_starttag(tag, attrs)


def inspect_preview(document, actions):
    ui = PreviewControls()
    ui.feed(document)
    ui.close()
    require(ui.scale == ["range", "35", "100", "1", "100"], "Scale range mismatch")
    require(all(ui.bindings.get(key) == key for key in QUALITY_ACTIONS)
            and set(ACTIONS) <= actions.keys(), "Quality mapping mismatch")
    return ui.bindings


EXERCISE = """
local state = {mode=0, resolution=0, locale=3, vsync=false, alwaysOnTop=false,
               activeFrameRate=60, inactiveFrameRate=24}
local fields, labels, classes, visible, saves = {}, {}, {}, {}, {}
local action, reject, writes, failures, reloads = nil, false, 0, 0, 0
local function copy(value)
    if type(value) == "table" then return {table.unpack(value)} end
    return value
end
local node = {
    get=function(_, c, k) assert(c=="azure.window-presentation"); return state[k] end,
    set=function(_, c, k, v) assert(c=="azure.window-presentation"); state[k]=v end
}
self = {
    find=function(_, n) assert(n=="room-display-window"); return node end,
    pressed=function(_, n) return n==action end,
    ui_class=function(_, n, cls, v) classes[n .. ":" .. cls]=v end,
    ui_focus=function() end,
    ui_text=function(_, n, v) labels[n]=v end,
    ui_visible=function(_, n, v) visible[n]=v end,
    ui_set_value=function(_, n, v) fields[n]=v end,
    ui_value=function(_, n) return fields[n] end,
    read_save=function(_, n) return copy(saves[n]) end,
    try_write_save=function(_, n, v)
        if reject then
            assert(n=="room-graphics-options")
            failures=failures+1
            return false
        end
        writes=writes+1
        saves[n]=copy(v)
        return true
    end
}
local function press(key)
    action=assert(bindings[key], key)
    update()
    action=nil
end
local function reopen()
    init()
    press("display-toggle")
    press("settings-tab-graphics")
    assert(visible["settings-graphics"])
end
local slot, slider = "room-graphics-options", "settings-scale-percent"
local names = {"low", "medium", "high"}
local function expect(index, scale, vsync)
    local request = graphicsRequest()
    assert(request.quality==names[index+1] and request["render.scalePercent"]==scale)
    assert(request.vsync==vsync and state.vsync==vsync)
    assert(tonumber(fields[slider])==scale and labels["settings-scale-value"]==scale .. "%")
    for i,name in ipairs(names) do
        assert(classes["settings-quality-" .. name .. ":selected"] == (index+1==i))
    end
    assert(state.resolution==0 and state.mode==0 and state.alwaysOnTop==false)
end
reopen()
expect(initial,100,false)
press("settings-quality-"..names[initial+1])
assert(writes==0 and saves[slot]==nil)
for _,boundary in ipairs({slider, "settings-tab-general", "settings-close"}) do
    local before=writes
    for i=99,35,-1 do
        fields[slider]=tostring(i)
        update()
        assert(writes==before and labels["settings-scale-value"]==i.."%")
        assert(graphicsRequest()["render.scalePercent"]==100)
    end
    press(boundary)
    assert(writes==before+1 and saves[slot][3]==35)
    reopen()
    expect(initial,35,false)
    fields[slider]="100"
    press(slider)
    press(slider)
    assert(writes==before+2)
end
for _,sync in ipairs({false,true}) do
    if not sync then press("settings-vsync-on") end
    press(sync and "settings-vsync-on" or "settings-vsync-off")
    assert(saves["room-vsync"][2]==sync)
    for scale=35,100 do
        fields[slider]=string.format("%d.000", scale)
        update()
        press(slider)
        for q=0,2 do
            press("settings-quality-" .. names[q+1])
            expect(q,scale,sync)
            local value = saves[slot]
            assert(#value==3 and value[1]==1 and value[2]==q and value[3]==scale)
            local count=writes
            press("settings-quality-" .. names[q+1])
            state.vsync=not sync
            reopen()
            reloads=reloads+1
            expect(q,scale,sync)
            assert(writes==count)
            reject=true
            fields[slider]=tostring(scale==100 and 35 or scale+1)
            press("settings-quality-" .. names[(q+1)%3+1])
            expect(q,scale,sync)
            assert(saves[slot]==value)
            assert(writes==count and labels["display-status"]=="Could not save display settings.")
            reject=false
        end
    end
end
assert(reloads==396 and failures==396)
local count=writes
for _,bad in ipairs({"34","101","60.5","inf","NaN","99x","1e2","","-5"}) do
    fields[slider]=bad
    update()
    expect(2,100,true)
end
assert(writes==count)
for locale=1,7 do
    state.locale=locale
    update()
    for _,id in ipairs({"settings-quality-label","settings-scale-label","settings-quality-low",
                         "settings-quality-medium","settings-quality-high"}) do
        assert(type(labels[id])=="string" and #labels[id]>0)
    end
end
for _,bad in ipairs({{1,3,50},{1,-1,90},{1,1.5,35},{1,1,101},{1,1,34},{1,1,"60"},
                      {1,1,75.5},{1,0},{1,0,50,42},{2,0,45}}) do
    saves[slot]=bad
    reopen()
    expect(initial,100,true)
    assert(writes==count)
end
press("settings-quality-" .. names[(initial+1)%3+1])
assert(writes==count and saves[slot][1]==2)
expect(initial,100,true)
saves[slot]=nil
reopen()
press("settings-tab-general")
press("settings-quality-low")
expect(initial,100,true)
press("settings-tab-graphics")
press("settings-rate-30")
assert(state.activeFrameRate==30)
press("settings-rates-reset")
assert(state.activeFrameRate==60 and state.inactiveFrameRate==24)
expect(initial,100,true)
"""


def trace_fsr(recovery):
    shaders = recovery / "UnityProject/ExportedProject/Assets/RecoveryShaderLibrary"
    core = shaders / "com.unity.render-pipelines.core/Runtime/PostProcessing/Shaders"
    urp = shaders / "com.unity.render-pipelines.universal/Shaders/PostProcessing"
    files = {
        core / "ffx/ffx_fsr1.hlsl": "22f8bd6c2236d0150e6f3ebf445278f4e5f4421383c0626affb1e5b7b6af903f",
        core / "FSRCommon.hlsl": "0c1dbec574a17adb78cb12bca2361904bdfde6392c6dc40c436e38ac873ef09d",
        urp / "EdgeAdaptiveSpatialUpsampling.shader": "d93d3cc385410abc4fdfe53f3cf351767d8e0f9ae6b0efc358b598785cfbc30f",
        urp / "FinalPost.shader": "451fc1f5c42be5697f5bf9aaf307fa6bc21b73ae5e91181b1361abd4c18fd4e8",
    }
    hashes = {p.name: checked(p, h) for p, h in files.items()}
    return dict(recoveryShaderSource="FSR 1 v1.20210629", sha256=hashes, shippedBinaryVerified=False)


def exercise(installation, recovery, initial_tier=2):
    receipt = installation / "rollback/approval-6850.json"
    checked(receipt, "1246c40990bc5db6647500b285f6009c0a3d5c54a9c06581aa43398dfda462a4")
    index = installation / "installation.json"
    checked(index, load(receipt)["installationSHA256"])
    data = load(index)
    root = Path(data["root"])
    room = root / "session" / ("room-" + data["project"])
    library = root / "session/runtime/bin/lua.dll"
    rml, script = room / "assets/timer.rml", room / "assets/display.lua"
    entry = room / "project.azureproject"
    for p in (library, rml, script, entry):
        checked(p, data["files"][p.relative_to(root).as_posix()])
    preview, document, program = assemble_preview(load(entry), rml.read_text(encoding="utf8"),
                                                  script.read_text(encoding="utf8"), initial_tier=initial_tier)
    actions = preview["runtime"]["input"]
    bindings = inspect_preview(document, actions)
    require(set(bindings.values()) <= actions.keys(), "Unbound input")
    table = ",".join(f'["{k}"]="{v}"' for k, v in bindings.items())
    fixture = f"\nlocal initial={initial_tier}\nlocal bindings={{" + table + "}\n"
    run_lua(library, [Script(program + fixture + EXERCISE)])
    checksums = [hashlib.sha256(text.encode()).hexdigest() for text in (document, program)]
    return dict(stage="memory-only", base=6850, previewSHA256=checksums, combinations=198,
                vsyncStates=2, reloads=396, rejectedWrites=396, locales=7,
                actualRenderVerified=False, diskPersistenceVerified=False, fsr=trace_fsr(recovery))


class GraphicsOptionsTest(unittest.TestCase):
    def setUp(self):
        self.project = {"runtime": {"input": {"display-toggle": []}}}
        self.doc = '<head></head><div class="settings-row"><span class="settings-row-label" id="display-vsync-label"></span></div>'
        self.script = "function init()\n    loadFrameRates()\nend\n    if open then editFrameRates() end"

    def test_preview_is_detached(self):
        original = deepcopy(self.project)
        project, doc, program = assemble_preview(self.project, self.doc, self.script)
        self.assertEqual(self.project, original)
        self.assertEqual(set(inspect_preview(doc, project["runtime"]["input"]).values()), set(ACTIONS))
        self.assertIn('["render.scalePercent"]', program)
        self.assertNotIn("@labels@", program)
        self.assertTrue(all(len(values) == 7 and all(values) for values in LABELS.values()))

    def test_initial_quality_matches_restart_policy(self):
        from tools.npr_room.room_graphics_restart import tier_settings
        base = b'{"schemaVersion":1,"values":{}}'
        default = assemble_preview(self.project, self.doc, self.script)
        for tier in (0, 1, 2):
            result = assemble_preview(self.project, self.doc, self.script, initial_tier=tier)
            config, origin = tier_settings(base, None, initial_tier=tier)
            self.assertEqual(origin, "factory-absent")
            self.assertEqual(config["values"], {"render.qualityTier": tier})
            self.assertEqual(result[:2], default[:2])
            self.assertIn(f"quality, percent, optionsLocale = {tier}, 100, nil", result[2])
            if tier == 2:
                self.assertEqual(result, default)
        for invalid in (-1, 3, "1", True, 1.0, None):
            with self.subTest(value=invalid), self.assertRaises(ValueError):
                assemble_preview(self.project, self.doc, self.script, initial_tier=invalid)

    def test_duplicate_and_incompatible_layout(self):
        for document in ("", self.doc * 2, self.doc + f'<input id="{SCALE_ID}"/>'):
            with self.subTest(document=document), self.assertRaises(ValueError):
                assemble_preview(self.project, document, self.script)
        self.project["runtime"]["input"][ACTIONS[0]] = []
        with self.assertRaises(ValueError):
            assemble_preview(self.project, self.doc, self.script)

    def test_bad_range_and_missing_binding(self):
        project, doc, _ = assemble_preview(self.project, self.doc, self.script)
        with self.assertRaisesRegex(ValueError, "Scale range"):
            inspect_preview(doc.replace('min="35"', 'min="0"'), project["runtime"]["input"])
        with self.assertRaisesRegex(ValueError, "Missing commit"):
            inspect_preview(doc.replace("data-action-on-blur", "other"), project["runtime"]["input"])
        with self.assertRaisesRegex(ValueError, "Quality mapping"):
            inspect_preview(doc, {})


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--installation", type=Path, required=True)
    parser.add_argument("--recovery", type=Path, required=True)
    parser.add_argument("--initial-tier", default=2, type=int, choices=(0, 1, 2))
    print(json.dumps(exercise(**vars(parser.parse_args())), indent=2))
