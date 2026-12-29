"""Desktop preset restoration and opt-in assembly."""

from copy import deepcopy
import unittest

from .room_graphics_defaults import DEFAULTS, RATES, graphics_defaults, verify_defaults
from .room_graphics_panel import CHOICE


class GraphicsDefaultsTests(unittest.TestCase):
    def setUp(self):
        self.project = {"runtime": {"input": {RATES: [], CHOICE: []}}}
        self.page = '<head></head><button id="settings-rates-reset" data-action="settings-rates-reset"></button>'
        self.script = '''local slot = "room-window-settings"
local vsyncSlot = "room-vsync"
local frameRateSlot = "room-frame-rates"
local graphicsSlot = "room-graphics-options"
local resetPanel
function init()
    displayedLocale, menuCaption = nil, nil
end
function update()
    if saved and not same(value, saved) then store(value) end
    show(value)
end
'''

    def test_reset_keeps_frame_control_and_preserves_inputs(self):
        old = deepcopy(self.project)
        project, page, script = graphics_defaults(self.project, self.page, self.script)
        self.assertEqual(self.project, old)
        self.assertEqual(project["runtime"]["input"], {RATES: [], CHOICE: [], DEFAULTS: []})
        for name in (RATES, DEFAULTS):
            self.assertEqual(page.count(f'data-action="{name}"'), 1)
        self.assertLess(script.index("if editDesktopReset(value)"), script.index("if saved and"))
        with self.assertRaises(ValueError):
            graphics_defaults(project, page, script)
        for mixed in ((old, page, script), (project, self.page, script), (project, page, self.script)):
            with self.assertRaises(ValueError):
                verify_defaults(*mixed)

    def test_reject_incompatible_save_slots_and_actions(self):
        for key in ("window-settings", "frame-rates", "vsync", "graphics-options"):
            for replacement in ("unknown", f'room-{key}", "room-{key}'):
                with self.subTest(key=key), self.assertRaises(ValueError):
                    graphics_defaults(self.project, self.page, self.script.replace("room-" + key, replacement))
        for name in (RATES, CHOICE, DEFAULTS):
            p = deepcopy(self.project)
            p["runtime"]["input"][name] = [1]
            with self.assertRaises(ValueError):
                graphics_defaults(p, self.page, self.script)
        for markup in (self.page * 2, self.page.replace("settings-rates-reset", "legacy")):
            with self.assertRaises(ValueError):
                graphics_defaults(self.project, markup, self.script)


MENU_CHECK = """
local choice_id = "settings-quality-choice"
local list_id = "settings-quality-menu"
local second = "settings-resolution-menu"
local function menu()
    local count = writes
    press(choice_id)
    assert(visible[list_id] and not visible[second] and writes == count)
end
reopen()
assert(not visible[list_id] and not visible[second])
menu()
press(choice_id)
assert(not visible[list_id])
menu()
press("display-resolution")
assert(not visible[list_id] and visible[second])
menu()
press("settings-tab-general")
assert(not visible[list_id] and not visible[second])
press("settings-tab-graphics")
menu()
press("display-toggle")
assert(not visible[list_id])
press("display-toggle")
for locale=1,7 do
    state.locale=locale
    update()
    assert(labels[choice_id] and labels[choice_id]==labels["settings-quality-" .. names[initial+1]])
end
state.locale=3
update()
"""

SLOT_CHECK = """
local state, values, pending, content, classes, presented, saves, writes, denied
local windowObject = {
    get=function(_,component,key) return state[key] end,
    set=function(_,component,key,v)
        state[key]=v
        if key=="scalePercent" then presented=presented+1 end
    end,
    has=function(_,component) return component=='azure.scene-sampling' end
}
self = {
    find=function(_,name) assert(name=='room-display-window');return windowObject end,
    pressed=function(_,key) return pending[key]==true end,
    ui_text=function(_,key,v) content[key]=v end,
    ui_value=function(_,key) return values[key] end,
    ui_set_value=function(_,key,v) values[key]=v end,
    ui_class=function(_,key,name,v) classes[key..'.'..name]=v end,
    ui_focus=function() end,
    ui_visible=function() end,
    read_save=function(_,key) return saves[key] end,
    try_write_save=function(_,key,v)
        if key==denied then return false end
        writes[#writes+1]=key
        saves[key]=v
        return true
    end
}
local function emit(...)
    pending={}
    for _,v in ipairs({...}) do pending[v]=true end
    update()
end
local function start(locale, savedRecord)
    values,pending,content,classes={},{},{},{}
    writes,denied,presented={},nil,0
    state={locale=locale,mode=1,resolution=0,alwaysOnTop=true,activeFrameRate=91,inactiveFrameRate=13,vsync=true,scalePercent=100}
    saves=savedRecord or {
        [graphicsSlot]={1,0,69},[slot]={1,1,0,true},[vsyncSlot]={1,true},[frameRateSlot]={1,91,13}}
    init()
    state.pending=false
    emit()
    emit("display-toggle")
    emit("settings-tab-graphics")
    assert(#writes==0)
    assert(content[desktopReset]==desktopCaptions[locale] or locale>7)
end
local function restored()
    assert(state.mode==0 and state.resolution==2 and state.alwaysOnTop and state.vsync==false)
    assert(state.activeFrameRate==60 and state.inactiveFrameRate==24)
    assert(state.scalePercent==100 and quality==2 and percent==100)
    assert(classes[desktopReset..".unavailable"]==true)
    assert(values["settings-scale-percent"]=="100")
end
for locale=1,7 do
    start(locale)
    local prev=presented
    assert(classes[desktopReset..".unavailable"]==false and state.scalePercent==69)
    values["settings-scale-percent"]="46"
    values["display-frame-active"]="210"
    emit(desktopReset,"settings-scale-commit","display-frame-active")
    assert(#writes==4 and presented==prev+1)
    assert(content['display-status']==desktopSaved[locale])
    restored()
    state.pending=false
    emit(desktopReset)
    assert(#writes==4 and presented==prev+1)
    start(locale,saves)
    restored()
    emit(desktopReset)
    assert(#writes==0)
end
for i,key in ipairs({frameRateSlot,vsyncSlot,graphicsSlot,slot}) do
    start(3)
    local before=saves[key]
    denied=key
    emit(desktopReset)
    assert(#writes==i-1 and saves[key]==before and content["display-status"]==desktopFailed[3])
    assert((state.activeFrameRate==60)==(i>1))
    assert((not state.vsync)==(i>2))
    assert((state.scalePercent==100)==(i>3))
    assert(state.mode==1 and state.resolution==0)
    start(3,saves)
    emit(desktopReset)
    assert(#writes==5-i)
    restored()
    for _,bad in ipairs({{},'bad',false,{2,1,3,true},{1,999,999,1},{1,1}}) do
        start(3)
        saves[key]=bad
        emit(desktopReset)
        assert(#writes==0 and saves[key]==bad and content["display-status"]==desktopFailed[3])
        assert(state.mode==1 and state.resolution==0 and state.scalePercent==69)
    end
end
start(3)
emit("display-toggle")
emit(desktopReset)
assert(#writes==0)
emit("display-toggle")
emit("settings-tab-general")
emit(desktopReset)
assert(#writes==0)
emit("settings-tab-graphics")
state.pending=true
emit(desktopReset)
assert(#writes==0)
state.pending=false
emit("settings-rates-reset")
assert(#writes==1 and writes[1]==frameRateSlot and state.activeFrameRate==60 and state.inactiveFrameRate==24)
assert(state.scalePercent==69 and state.mode==1 and state.resolution==0)
start(3,{})
assert(quality==1 and percent==100)
emit(desktopReset)
assert(#writes==4)
restored()
"""


def exercise(installation):
    import hashlib

    from .room_graphics_live import (ENTRY, LEVEL, PROJECT, SCRIPT, STARTUP, TRANSITION, UI, approved, interactive_preview)
    from .room_graphics_panel import desktop_panel, verify_layout
    from .room_parity_audit import Script, checked, load, require, run_lua
    from .room_ui_project import replace_once
    from .test_room_graphics_options import EXERCISE, inspect_preview

    root, files, _ = approved(installation)
    room = root / "session" / ("room-" + PROJECT)
    lib = root / "session/runtime/bin/lua.dll"
    for path in [lib, *(room / k for k in (ENTRY, LEVEL, UI, SCRIPT, TRANSITION, STARTUP))]:
        checked(path, files[path.relative_to(root).as_posix()])
    assembled = interactive_preview(
        load(room / ENTRY), load(room / LEVEL), (room / UI).read_text(encoding="utf8"),
        (room / SCRIPT).read_text(encoding="utf8"), load(room / TRANSITION),
        (room / STARTUP).read_text(encoding="utf8"), "audit-desktop-options", initial_tier=1)
    project, page, script = graphics_defaults(*desktop_panel(assembled[ENTRY], assembled[UI], assembled[SCRIPT]))
    verify_layout(True, project, page, script)
    verify_defaults(project, page, script)
    bindings = inspect_preview(page, project["runtime"]["input"])
    require(len(bindings) == 27 and bindings[CHOICE] == CHOICE and bindings[DEFAULTS] == DEFAULTS,
            "Unexpected desktop graphics actions")
    table = ",".join(f'["{k}"]="{v}"' for k, v in bindings.items())
    fixture = "\nlocal initial=1\nlocal bindings={" + table + "}\n"
    body = replace_once(EXERCISE, "local node = {",
                        "local node = { has=function(_,c) assert(c=='azure.scene-sampling'); return false end,")
    marker = "reopen()\nexpect(initial,"
    body = replace_once(body, marker, MENU_CHECK + marker)
    marker = '            press("settings-quality-" .. names['
    require(body.count(marker) == 3, "Missing accepted and refused graphics selections")
    body = body.replace(marker, "            menu()\n" + marker)
    marker = "            expect(q,scale,sync)"
    require(body.count(marker) == 3, "Missing graphics reload checks")
    body = body.replace(marker,
                        "            assert(not visible[list_id] and labels[choice_id]==labels['settings-quality-' .. names[q+1]])\n"
                        + marker)
    run_lua(lib, [Script(script + fixture + body), Script(script + SLOT_CHECK)])
    digests = [hashlib.sha256(x.encode()).hexdigest() for x in (page, script)]
    return dict(assembly=digests, actions=len(bindings), locales=7, combinations=198, reloads=396,
                refusalCases=396, resetSlots=4, invalidRecords=24, storage="memory", renderer=False)


if __name__ == "__main__":
    import argparse
    import json
    from pathlib import Path
    parser = argparse.ArgumentParser()
    parser.add_argument("installation", type=Path)
    print(json.dumps(exercise(parser.parse_args().installation), indent=2))
