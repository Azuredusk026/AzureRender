"""Stage the Room track browser and utility panels for the mounted production layout."""
import argparse
import json
import shutil
from pathlib import Path

from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_dashboard import ASSETS
from tools.npr_room.room_ui_project import replace_once, room_copy, update_ui_receipts
from tools.npr_room.room_utility_panels import (
    FRAME_RATES, display_labels, localize_script, note_labels, task_labels, utility_labels, utility_markup, window_labels,
)
from tools.npr_room.pbr_materials import write


def browser_document(document, count):
    rows = []
    for number in range(1, count + 1):
        key = f"music-browse-{number}"
        rows.append(
            f'<button id="{key}" data-action="{key}">'
            f'<span id="{key}-title"></span><span class="artist" id="{key}-artist"></span></button>'
        )
    before, after = document.rsplit("</style>", 1)
    styles = (ASSETS / "music-browser.rcss").read_text(encoding="utf-8")
    document = before + styles + "\n</style>" + after
    marker = '<div id="music-list-box"'
    browser = '<div id="music-browser">\n' + "\n".join(rows) + '\n</div>\n'
    return replace_once(document, marker, browser + marker)


def browser_controller(program):
    program = localize_script(program, [
        ("Mute", "静音", "靜音"),
        ("Unmute", "取消静音", "取消靜音"),
        ("Music settings could not be saved", "音乐设置保存失败", "音樂設定儲存失敗"),
        ("Music is unavailable. Press Play to retry.", "音乐暂时不可用，请点击播放重试。", "音樂暫時無法使用，請按播放重試。"),
    ])
    program = replace_once(program, 'tostring(volume) .. "%"', 'string.format("%d%%", volume)')
    marker = '        if track then self:ui_text(id, track[3]) end'
    program = replace_once(program, marker, marker + '''
        self:ui_class(id, "selected", available[first + row] == current)''')
    marker = "local function updateDisplay()"
    program = replace_once(program, marker, '''local highlighted
local function highlightTrack()
    if highlighted == current then return end
    if highlighted then self:ui_class("music-browse-" .. highlighted, "selected", false) end
    highlighted = current
    self:ui_class("music-browse-" .. current, "selected", true)
end

local function updateDisplay()
    highlightTrack()''')
    marker = "    available = visible"
    program = replace_once(program, marker, marker + '''
    for index, song in ipairs(tracks) do
        local id = "music-browse-" .. index
        self:ui_visible(id, allowed[index] == true)
        if allowed[index] then
            self:ui_text(id .. "-title", song[3])
            self:ui_text(id .. "-artist", song[4])
        end
    end''')
    marker = '        self:ui_visible("music-list-box", listOpen)'
    program = replace_once(program, marker, marker + '''
        self:ui_visible("music-browser", not listOpen)''')
    marker = '        if open and watchChapters then refreshAvailability() end'
    program = replace_once(program, marker, marker + '''
        if open then
            updateDisplay()
            if not listOpen then self:ui_focus("music-browse-" .. current) end
        end''')
    marker = '    elseif self:pressed("music-quiet") then'
    program = replace_once(program, marker, '''    elseif not listOpen and selectBrowserTrack() then
        return true
''' + marker)
    marker = "local function processControls()"
    return replace_once(program, marker, '''local function selectBrowserTrack()
    for _, index in ipairs(available) do
        if self:pressed("music-browse-" .. index) then
            shuffle = false
            setOrder()
            start(index)
            return true
        end
    end
    return false
end

''' + marker)


def stage(room, output):
    tracks = json.loads((room / "music-receipt.json").read_bytes())["tracks"]
    if not tracks:
        raise ValueError("Empty track catalogue")
    config = json.loads((room / "project.azureproject").read_bytes())
    actions = config["runtime"]["input"]
    for action in ["timer-stopwatch", "settings-rates-reset", *(f"settings-rate-{key}" for key in FRAME_RATES)]:
        actions.setdefault(action, [])
    for number in range(1, len(tracks) + 1):
        key = f"music-browse-{number}"
        if key in actions:
            raise ValueError(f"Duplicate browser action {key}")
        actions[key] = []
    files = {
        "documentSHA256": ("timer.rml", lambda text: utility_markup(browser_document(text, len(tracks)))),
        "scriptSHA256": ("pomodoro.lua", utility_labels),
        "musicScriptSHA256": ("music.lua", browser_controller),
        "notesScriptSHA256": ("notes.lua", note_labels),
        "todoScriptSHA256": ("todo.lua", task_labels),
        "ambientScriptSHA256": ("ambient.lua", window_labels),
        "displayScriptSHA256": ("display.lua", display_labels),
    }
    with room_copy(room, output) as project:
        catalogue = room / "window-catalog-assembly.json"
        if catalogue.exists():
            shutil.copyfile(catalogue, project / catalogue.name)
        entry = project / "project.azureproject"
        before = digest(entry)
        write(entry, config)
        changes = {"projectSHA256": (before, digest(entry))}
        for key, (name, transform) in files.items():
            path = project / "assets" / name
            if path.stat().st_nlink != 1:
                raise ValueError(f"Expected an independent UI file: {name}")
            before = digest(path)
            path.write_text(transform(path.read_text(encoding="utf-8")), encoding="utf-8", newline="\n")
            changes[key] = before, digest(path)
        update_ui_receipts(project, **changes)
        receipt = {"schemaVersion": 1, "tracks": len(tracks),
                   "inputs": {key: pair[0] for key, pair in changes.items()},
                   "output": {key: pair[1] for key, pair in changes.items()}}
        write(project / "room-browser-receipt.json", receipt)
    return receipt


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("room", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    print(json.dumps(stage(args.room, args.output)))
