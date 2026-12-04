local pressed, visible, focus = {}, {}, nil
local host = {}
function host:pressed(action) return pressed[action] or false end
function host:ui_visible(id, shown) visible[id] = shown end
function host:ui_focus(id) focus = id end

local toolbar = new_room_toolbar(host)
local function step(action, locked)
    pressed = action and {[action] = true} or {}
    toolbar:update(locked or false)
end

step("room-ui-hide", true)
assert(visible["room-interface"] ~= false)
step("room-ui-hide")
assert(visible["room-interface"] == false and visible["room-ui-restore"] == true)
assert(focus == "room-ui-restore")
step("room-exit-open")
assert(visible["room-exit-dialog"] ~= true)
step("room-ui-restore")
assert(visible["room-interface"] == true and visible["room-ui-restore"] == false)
assert(focus == "room-ui-hide")

step("room-exit-open")
assert(visible["room-exit-dialog"] == true and focus == "room-exit-cancel")
step("room-exit-dismiss")
assert(visible["room-exit-dialog"] == false and focus == "room-exit-open")
step("room-exit-open")
step("room-exit-cancel")
assert(visible["room-exit-dialog"] == false)
step("room-exit-open")
step(nil, true)
assert(visible["room-exit-dialog"] == false)
step("room-exit-open", true)
assert(visible["room-exit-dialog"] == false)
step("room-ui-hide")
step(nil, true)
assert(visible["room-interface"] == true and visible["room-ui-restore"] == false)
