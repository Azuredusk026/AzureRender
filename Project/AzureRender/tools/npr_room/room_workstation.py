"""Install the additional room controls on the assembled dashboard."""
import argparse
import re
from pathlib import Path

from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_dashboard import ASSETS, extract
from tools.npr_room.room_ui_project import replace_once, room_copy, update_ui_receipts


def button(identity, action, label, inside, css=""):
    style = f' class="{css}"' if css else ""
    return (f'<button id="{identity}" data-action="{action}" aria-label="{label}"{style}>'
            f'{inside}</button>')


def shape(name, contents):
    return f'<span class="room-icon {name}" aria-hidden="true">{contents}</span>'


def icon(kind):
    line = '<span class="room-icon-line%s"></span>'
    mark = '<span class="room-icon-check"></span>'
    if kind == "notebook":
        return shape(kind, "".join(line % suffix for suffix in ("", " second", " third")))
    if kind == "todo":
        return shape(kind, mark)
    if kind == "calendar":
        return shape(kind, line % "" + mark)
    if kind == "grid":
        return shape("calendar grid", "".join(line % suffix for suffix in ("", " second", " third")))
    if kind == "eye":
        return shape(kind, '<span class="room-icon-pupil"></span>')
    if kind == "door":
        return shape(kind, '<span class="room-icon-exit"></span>')
    raise ValueError(kind)


def replace_symbol(document, name, artwork):
    pattern = rf'(<button id="{name}"[^>]*>)<span class="room-tool-symbol" aria-hidden="true">[^<]*</span>'
    match, = re.finditer(pattern, document)
    return replace_once(document, match.group(), match[1] + artwork)


def dial_markup():
    arrow = '<span class="room-arrow" aria-hidden="true"></span>'
    labels = (("work", "focus"), ("break", "rest"), ("rounds", "rounds"))
    dial = []
    for key, label in labels:
        modifiers = []
        for name, display in (("up", "Increase"), ("down", "Decrease")):
            modifiers.append(button(f"room-dial-{key}-{name}", f"timer-{key}-{name}", f"{display} {label}",
                                    arrow, f"room-dial-button room-dial-{name}"))
        fields = (f'<span class="room-small-dial-label" id="room-dial-{key}-label"></span>'
                  f'<span class="room-small-dial-value" id="room-dial-{key}-value"></span>')
        if key == "rounds":
            fields = fields.replace(' class="room-small-dial-label"', '').replace(' class="room-small-dial-value"', '')
        style = ' class="room-small-dial"' if key != "rounds" else ""
        dial.append(f'<div id="room-dial-{key}"{style}>{fields}{"".join(modifiers)}</div>')
    return '<div id="room-dial-adjustments">' + "\n".join(dial) + '</div>'


def apply_theme(document):
    """Apply the room's authored surfaces and keep existing input elements."""
    before, after = document.rsplit("</style>", 1)
    styles = (ASSETS / "room-theme.rcss").read_text(encoding="utf-8")
    document = before + "\n" + styles + "\n</style>" + after
    dial, = re.findall(r'<div id="room-timer-dial"(?: [^>]*)?>', document)
    document = replace_once(document, dial, dial + '<span class="room-timer-inset" aria-hidden="true"></span>')
    glyph = '<span class="music-mode-glyph" aria-hidden="true"></span>'
    line = '<span class="room-mode-line"></span><span class="room-mode-line return"></span>'
    arrow = '<span class="room-mode-arrow"></span><span class="room-mode-arrow return"></span>'
    if document.count(glyph) != 2:
        raise ValueError("Room playback mode controls are missing")
    return document.replace(glyph, glyph.replace("</span>", line + arrow + "</span>"))


def layout(document):
    before, after = document.rsplit("</style>", 1)
    styles = (ASSETS / "room-workstation.rcss").read_text(encoding="utf-8")
    progress = "\n".join(f"#music-progress-fill.music-progress-{percent} {{ width: {percent}%; }}"
                         for percent in range(1, 101))
    document = before + styles + progress + "\n</style>" + after
    document, clock = extract(document, "span", "room-clock-hour")
    document, date = extract(document, "span", "room-clock-day")
    marker = '<div id="room-clock-date">'
    document = replace_once(document, marker, marker + date + clock)
    document, _ = extract(document, "button", "timer-toggle-button")
    start = '<div id="room-timer-dial">'
    play = button("timer-toggle-button", "timer-toggle", "Start or pause timer",
                  '<span id="timer-play-mark"></span><span id="timer-toggle-label"></span>')
    document = replace_once(document, start, start + dial_markup() + play)

    for identity, kind in (("notes-toggle","notebook"),("todo-toggle","todo"),
                           ("room-ui-hide","eye"),("room-exit-open","door")):
        document = replace_symbol(document, identity, icon(kind))
    document, stats = extract(document, "button", "timer-stats")
    stats = stats.split(">", 1)[0] + ' aria-label="Calendar">' + icon("grid") + (
        '<span class="room-tool-hint" id="timer-stats-label"></span></button>')
    habit = button("room-habit-shortcut","calendar-habits-toggle","Habits",icon("calendar") + (
        '<span class="room-tool-hint" id="room-habit-shortcut-label"></span>'))
    hero = '<div id="opening-room-facilities">'
    document = replace_once(document, hero, hero + stats + habit)
    notice = '<span id="opening-story-notice-badge" style="display: none;"></span>'
    marker = '<button id="opening-story-start"'
    document = replace_once(document, marker, notice + marker)

    artwork = '<span class="music-direction-symbol" aria-hidden="true"></span>'
    for name, label in (("previous","Previous track"),("next","Next track")):
        identity = "music-" + name
        document, tag = extract(document, "button", identity)
        full = '<div id="room-music-bar">'
        document = replace_once(document, full, full + button(identity,identity,label,artwork))
    controls = []
    for name, label in (("repeat","Repeat mode"),("shuffle","Shuffle mode")):
        identity = "music-" + name
        document, _ = extract(document, "button", identity)
        controls.append(button(identity,identity,label,'<span class="music-mode-glyph" aria-hidden="true"></span>'))
    widgets = ('<div id="music-progress" aria-hidden="true"><div id="music-progress-fill"></div></div>'
               '<span id="music-position"></span>')
    marker = '<div id="room-music-bar">'
    return apply_theme(replace_once(document, marker, marker + widgets + "".join(controls)))


def timer_controller(program):
    marker = "local roomDashboard\n"
    program = replace_once(program, marker, marker + "local roomWorkstation\n")
    marker = 'function new_room_dashboard(host, translate)'
    program = replace_once(program, marker, 'function new_room_dashboard(host, translate, weekday)')
    marker = '        for id, label in pairs(labels) do host:ui_text(id, translate(label)) end'
    program = replace_once(program, marker, marker + "\n        lastMinute = nil")
    marker = '                host:ui_text("room-clock-day", stamp:sub(1, 4) .. "." .. stamp:sub(5, 6) .. "." .. stamp:sub(7, 8))'
    program = replace_once(program, marker, '''                local day = stamp:sub(1, 4) .. "." .. stamp:sub(5, 6) .. "." .. stamp:sub(7, 8)
                local name = weekday(stamp:sub(1, 8))
                host:ui_text("room-clock-day", name and (day .. "  " .. name) or day)''')
    anchor, = re.findall(r'    local function weekdayLabel\(index\)\n[^\n]+\n    end',program)
    program = replace_once(program, anchor, anchor + '''
    function calendar:weekday_name(day)
        if validDate(day) then return weekdayLabel(dateWeekday(day) + 1) end
    end
''')
    marker = "    roomDashboard = new_room_dashboard(self, translate)"
    program = replace_once(program, marker, '''    roomDashboard = new_room_dashboard(self, translate,
        function(day) return workCalendar and workCalendar:weekday_name(day) end)
    roomWorkstation = new_room_workstation(self, translate)
    roomWorkstation:localize()''')
    marker = "    roomDashboard:update(dt, workCalendar and workCalendar:progress(),"
    program = replace_once(program, marker,
                           '    roomWorkstation:timer(phase == "idle" and not countupMode, settings)\n' + marker)
    marker = "    if languageChanged then roomDashboard:localize() end"
    program = replace_once(program, marker,
                           "    if languageChanged then\n        roomDashboard:localize()\n        roomWorkstation:localize()\n    end")
    program = replace_once(program, 'host:ui_text("timer-toggle-button", toggle)',
                           'host:ui_text("timer-toggle-label", toggle)')
    program = replace_once(program, 'host:ui_text("timer-stats", label("statistics"))',
                           'host:ui_text("timer-stats-label", label("statistics"))')
    marker = '        if self:pressed("timer-stats") and (not statsOpen or workCalendar:close_month_view()) then'
    program = replace_once(program, marker, '''        if not statsOpen and self:pressed("calendar-habits-toggle") then
            statsOpen = true
            self:ui_visible("work-stats", true)
        end
''' + marker)
    marker = '        visible("start", nextChapter and true or false)'
    program = replace_once(program, marker, marker + '\n        visible("notice-badge", nextChapter ~= nil)')
    source = (ASSETS / "room-workstation.lua").read_text(encoding="utf-8")
    result = source + "\n" + program
    if len(result.encode("utf-8")) > 1024**2:
        raise ValueError("Room script exceeds the runtime byte limit")
    return result


def music_controller(program):
    marker = '    elseif not open then\n        return false\n    elseif self:pressed("music-repeat") then'
    program = replace_once(program, marker, '    elseif self:pressed("music-repeat") then')
    marker = '    elseif self:pressed("music-quiet") then'
    program = replace_once(program, marker, '    elseif not open then\n        return false\n' + marker)
    for marker, name, value in (
        ('    self:ui_text("music-repeat", repeatOne and "Repeat one" or "Repeat off")', "music-repeat", "repeatOne"),
        ('    self:ui_text("music-shuffle", shuffle and "Shuffle on" or "Shuffle off")', "music-shuffle", "shuffle"),
    ):
        program = replace_once(program, marker, f'    self:ui_class("{name}", "enabled", {value})')
    marker = "function update(dt)"
    program = replace_once(program, marker, '''local lastPosition, lastFraction
local function showPosition(position, duration)
    local elapsed = math.floor(math.max(0, math.min(position, duration)))
    local fraction = duration > 0 and math.floor(100 * elapsed / duration) or 0
    local function clock(seconds)
        return string.format("%d:%02d", seconds // 60, seconds % 60)
    end
    local caption = clock(elapsed) .. " / " .. clock(math.floor(duration))
    if caption ~= lastPosition then
        self:ui_text("music-position", caption)
        lastPosition = caption
    end
    if fraction ~= lastFraction then
        if lastFraction and lastFraction > 0 then
            self:ui_class("music-progress-fill", "music-progress-" .. lastFraction, false)
        end
        if fraction > 0 then
            self:ui_class("music-progress-fill", "music-progress-" .. fraction, true)
        end
        lastFraction = fraction
    end
end

''' + marker)
    marker = "    local source = selectedSource()\n    if playing and not source:audio_playing()"
    return replace_once(program, marker, "    local source = selectedSource()\n"
                        + "    showPosition(started and source:audio_position() or 0, tracks[current][5])\n"
                        + "    if playing and not source:audio_playing()")


def stage(room, output):
    with room_copy(room, output) as project:
        edits = (("timer.rml","documentSHA256",layout),("pomodoro.lua","scriptSHA256",timer_controller),
                 ("music.lua","musicScriptSHA256",music_controller))
        changes = {}
        for file, field, transform in edits:
            path = project/"assets"/file
            if path.stat().st_nlink != 1:
                raise ValueError(f"The room output is shared: {file}")
            before = digest(path)
            path.write_text(transform(path.read_text(encoding="utf-8")),encoding="utf-8",newline="\n")
            changes[field] = (before,digest(path))
        update_ui_receipts(project, **changes)
        write(project/"room-workstation-receipt.json", {"schemaVersion":1,"outputs":{k:v[1] for k,v in changes.items()}})
    return changes


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("room","output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    stage(args.room,args.output)
