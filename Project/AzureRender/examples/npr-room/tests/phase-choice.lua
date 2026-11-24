local action, worked, eligible, inBreak, inWork, openings = nil, 0, false, false, false, 0
self = {
    read_save = function(_, key) if key == "pomodoro-settings" then return {1, 25, 5, 2} end end,
    try_write_save = function() return true end,
    pressed = function(_, key) return key == action end,
    find = function() end, ui_text = function() end, ui_visible = function() end,
}
function new_work_choice()
    return {
        recordWork = function(_, seconds) worked = worked + seconds end,
        enable = function() assert(worked > 0); eligible = true end,
        resetWindow = function() eligible = false end,
        complete = function() eligible, worked = true, 0 end,
        step = function(_, dt, mayStart)
            if action == "room-voice-talk" and eligible and mayStart then
                eligible, openings = false, openings + 1
                return true
            end
        end,
    }
end
function new_room_voice()
    return function(_, _, _, _, work, rest) inWork, inBreak = work, rest end
end
local function press(key)
    action = key
    update(0)
    action = nil
end
init()
press("timer-toggle")
update(2)
press("timer-skip")
assert(eligible and inBreak, "Working interval must enable a break choice")
press("room-voice-talk")
press("room-voice-talk")
assert(openings == 1)
press("timer-skip")
assert(not eligible and inWork)
press("timer-reset")
press("timer-mode")
press("timer-toggle")
assert(not eligible)
update(3)
press("timer-toggle")
assert(eligible and inBreak and not inWork, "Paused count-up enters the break talk phase")
press("room-voice-talk")
assert(openings == 2)
press("timer-toggle")
assert(not eligible and inWork)
