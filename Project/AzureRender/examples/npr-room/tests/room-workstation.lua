local calls, texts, shown = 0, {}, nil
local host = {}
function host:ui_text(id, text) texts[id] = text; calls = calls + 1 end
function host:ui_visible(id, visible)
    assert(id == "room-dial-adjustments")
    shown = visible
end
local view = new_room_workstation(host, function(values) return values[3] end)
view:localize()
assert(texts["room-dial-work-label"] == "创作" and texts["room-habit-shortcut-label"] == "习惯")
local values = {31,5,99}
view:timer(true, values)
assert(shown and texts["room-dial-work-value"] == "31" and texts["room-dial-break-value"] == "5")
assert(texts["room-dial-rounds-value"] == "99")
local previousCalls = calls
view:timer(false, values)
assert(shown == false and calls == previousCalls)
view:timer(true, {32,6,98})
assert(shown and texts["room-dial-work-value"] == "32" and texts["room-dial-break-value"] == "6")
assert(texts["room-dial-rounds-value"] == "98")
