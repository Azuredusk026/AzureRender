local saved, pressed, selected, visible = nil, nil, nil, {}
local focused
local calls, available = 0, true
local host = {}
function host:read_save(name) assert(name=="pomodoro-presets"); return saved end
function host:try_write_save(name, value) assert(name=="pomodoro-presets"); saved=value; return true end
function host:pressed(name) return name==pressed end
function host:ui_visible(name, value) visible[name]=value end
function host:ui_text() end
function host:ui_focus(name) focused = name end
local function instantiate()
    return new_room_timer_presets(host, function(text) return text[2] end, function(value)
        calls, selected = calls + 1, value
        return true
    end)
end
local presets = instantiate()
pressed = "timer-presets-toggle"
presets(available, {20, 4, 3})
assert(visible["timer-presets-panel"])
assert(focused=="timer-preset-run-1")
pressed = "timer-preset-save-3"
presets(available, {20, 4, 3})
assert(#saved[2]==5 and saved[2][3][1]==20 and saved[2][1][1]==25)
presets = instantiate()
pressed = "timer-presets-toggle"
presets(available, {25, 5, 2})
pressed = "timer-preset-run-3"
assert(presets(available, {25, 5, 2}))
assert(calls==1 and selected[1]==20 and selected[2]==4 and selected[3]==3)
assert(not visible["timer-presets-panel"])
assert(focused=="timer-toggle-button")
assert(not presets(false, {25, 5, 2}) and calls==1)
saved={2,{}}
presets=instantiate()
pressed="timer-presets-toggle"
presets(available, {20, 4, 3})
pressed="timer-preset-save-3"
presets(available, {20, 4, 3})
assert(saved[1]==2 and #saved[2]==0)
pressed="timer-presets-close"
presets(available, {20, 4, 3})
assert(focused=="timer-presets-toggle" and not visible["timer-presets-panel"])
