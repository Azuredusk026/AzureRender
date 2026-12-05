"""Mount the room dashboard on a display-enabled room with the native controllers."""
import argparse
import json
import math
from pathlib import Path
import re

from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_ui_project import replace_once, room_copy, update_ui_receipts

ASSETS = Path(__file__).resolve().parents[2] / "examples/npr-room/assets"


def extract(document, element, identity):
    pattern = rf'<{element} id="{identity}"[^<>]*>.*?</{element}>'
    markup, = re.findall(pattern, document, flags=re.S)
    return replace_once(document, markup, ""), markup


def level_ring():
    marks = []
    for index in range(16):
        angle = 2 * math.pi * index / 16
        x = 50 + math.sin(angle) * 42
        y = 50 - math.cos(angle) * 42
        marks.append(f'<span id="room-level-step-{index + 1}" class="room-level-step" '
                     f'style="left: {x:.2f}%; top: {y:.2f}%;"></span>')
    return ('<div id="room-level-ring" style="display: none;">\n' + "\n".join(marks)
            + '\n<span id="room-level-label"></span><span id="room-level-number"></span>\n</div>')


def layout(document):
    styles = (ASSETS / "room-dashboard.rcss").read_text(encoding="utf-8")
    document = document.replace("border: .32vh #e2edf3; border-radius: 100%;",
                                "border: .32vh #e2edf3; border-radius: 1.05vh;")
    before, after = document.rsplit("</style>", 1)
    document = before + styles + "</style>" + after
    facilities = '<div id="opening-room-facilities">'
    metadata = ('<div id="room-dock-shade"></div>\n'
                '<div id="room-clock-date"><span id="room-clock-hour"></span>'
                '<span id="room-clock-day"></span></div>')
    document = replace_once(document, facilities, facilities + "\n" + metadata)
    document, timer = extract(document, "span", "timer-value")
    document, phase = extract(document, "span", "timer-phase")
    timer_mount = '<div id="timer">'
    dial = '\n<div id="room-timer-dial">' + timer + phase + level_ring() + '</div>'
    document = replace_once(document, timer_mount, timer_mount + dial)

    document, title = extract(document, "span", "music-title")
    document, credit = extract(document, "span", "music-credit")
    document, previous = extract(document, "button", "music-previous")
    document, next_track = extract(document, "button", "music-next")
    document, _ = extract(document, "button", "music-play")
    document, toggle = extract(document, "button", "music-toggle")
    previous = previous.split(">", 1)[0] + ' aria-label="Previous track">‹</button>'
    next_track = next_track.split(">", 1)[0] + ' aria-label="Next track">›</button>'
    play = ('<button id="music-play" data-action="music-play" aria-label="Play or pause">'
            '<span id="music-play-symbol"></span></button>')
    dock = '<div id="room-music-bar">\n' + "\n".join((title, credit, previous, play, next_track, toggle)) + '\n</div>'
    marker = '<div id="music-panel" style="display: none;">'
    return replace_once(document, marker, dock + "\n" + marker)


def timer_controller(program):
    dashboard = (ASSETS / "room-dashboard.lua").read_text(encoding="utf-8")
    marker = "local roomPresets\n"
    program = replace_once(program, marker, marker + "local roomDashboard\n")
    marker = "    function calendar:progress()"
    program = replace_once(program, marker, """    function calendar:progressFraction()
        if not rewards then return 0 end
        local threshold = rewards.levelThresholds[progression[1]] or rewards.fallbackThreshold
        return math.max(0, math.min(1, progression[2] / threshold))
    end

""" + marker)
    marker = "local function updateDisplay()"
    helper = """local function updateDashboard(dt)
    roomDashboard:update(dt, workCalendar and workCalendar:progress(),
                         workCalendar and workCalendar:progressFraction(), phase ~= "idle" and not paused)
end

"""
    program = replace_once(program, marker, helper + marker)
    marker = '        self:ui_visible("work-progression", workCalendar:progress() ~= nil)\n    end\n    updateDisplay()'
    program = replace_once(program, marker, """        self:ui_visible("work-progression", workCalendar:progress() ~= nil)
    end
    roomDashboard = new_room_dashboard(self, translate)
    roomDashboard:localize()
    updateDashboard(0)
    updateDisplay()""")
    marker = "    local languageChanged = roomLanguage and roomLanguage:update()"
    program = replace_once(program, marker, marker + "\n    if languageChanged then roomDashboard:localize() end"
                           + "\n    updateDashboard(dt)")
    program = dashboard + "\n" + program
    if len(program.encode("utf-8")) > 1024**2:
        raise ValueError("Room timer script exceeds the runtime byte limit")
    return program


def music_controller(program):
    marker = '    self:ui_text("music-play", playing and "Pause" or "Play")'
    program = replace_once(program, marker, '    self:ui_class("music-play-symbol", "active", playing)')
    marker = '    if not open then return false end\n    if self:pressed("music-list") then'
    program = replace_once(program, marker, '    if open and self:pressed("music-list") then')
    marker = '    elseif self:pressed("music-repeat") then'
    return replace_once(program, marker, '    elseif not open then\n        return false\n' + marker)


def stage(room, output):
    with room_copy(room, output) as project:
        files = {"documentSHA256": (layout, "timer.rml"), "scriptSHA256": (timer_controller, "pomodoro.lua"),
                 "musicScriptSHA256": (music_controller, "music.lua")}
        changes = {}
        for field, (compile_file, name) in files.items():
            path = project / "assets" / name
            if path.stat().st_nlink != 1:
                raise ValueError(f"The output document is shared: {name}")
            original = digest(path)
            path.write_text(compile_file(path.read_text(encoding="utf-8")), encoding="utf-8", newline="\n")
            changes[field] = (original, digest(path))
        update_ui_receipts(project, **changes)
        receipt = {"schemaVersion": 1, "inputs": {name: pair[0] for name, pair in changes.items()},
                   "output": {name: pair[1] for name, pair in changes.items()}}
        write(project / "room-dashboard-receipt.json", receipt)
    return receipt


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ("room", "output"):
        parser.add_argument("--" + option, type=Path, required=True)
    args = parser.parse_args()
    print(json.dumps(stage(args.room, args.output)))
