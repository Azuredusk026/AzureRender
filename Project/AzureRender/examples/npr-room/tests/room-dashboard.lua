local stamp = "20261205235918"
local text, visible, class = {}, {}, {}
local host = {}
function host:local_datetime() return stamp end
function host:ui_text(id, value) text[id] = value end
function host:ui_visible(id, value) visible[id] = value end
function host:ui_class(id, state, value) class[id .. "/" .. state] = value end

local dashboard = new_room_dashboard(host, function(labels) return labels[3] end)
dashboard:localize()
assert(text["room-level-label"] == "等级")
assert(text["music-toggle"] == "音乐")
dashboard:update(0, {9, 30, 100}, .5, false)
assert(text["room-clock-hour"] == "23:59" and text["room-clock-day"] == "2026.12.05")
assert(visible["room-level-ring"] and text["room-level-number"] == "9")
assert(class["room-level-step-8/earned"] and not class["room-level-step-9/earned"])
assert(not class["room-timer-dial/active"])
stamp = "20261206000002"
dashboard:update(.5, {10, 0, 100}, 0, true)
assert(text["room-clock-hour"] == "00:00" and text["room-clock-day"] == "2026.12.06")
assert(text["room-level-number"] == "10" and not class["room-level-step-1/earned"])
assert(class["room-timer-dial/active"])
dashboard:update(0, nil, nil, false)
assert(not visible["room-level-ring"] and not class["room-timer-dial/active"])
