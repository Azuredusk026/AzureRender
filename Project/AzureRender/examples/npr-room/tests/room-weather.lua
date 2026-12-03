local state, visible, pressed = "dry", false, false
local writes = {}
local node = {}

function node:get(kind, field)
    if kind == "azure.animator" and field == "state" then return state end
    assert(kind == "azure.renderable" and field == "visible")
    return visible
end

function node:set(kind, field, value)
    writes[#writes + 1] = {field, value}
    if kind == "azure.animator" and field == "state" then
        state = value
    else
        assert(kind == "azure.renderable" and field == "visible")
        visible = value
    end
end

self = {
    find = function(_, id)
        assert(id == "room-window-rain")
        return node
    end,
    pressed = function(_, action)
        assert(action == "room-toggle-rain")
        return pressed
    end,
}

local function toggle()
    pressed = true
    update(1 / 60)
    pressed = false
end

init()
update(1 / 60)
assert(state == "dry" and not visible and #writes == 0)
toggle()
assert(state == "fading-in" and visible and writes[1][1] == "visible")
toggle()
assert(state == "fading-in" and visible and #writes == 2)
state = "wet"
update(1 / 60)
assert(state == "fading-out" and visible)
toggle()
assert(state == "fading-out" and visible and #writes == 3)
state = "dry"
update(1 / 60)
assert(state == "fading-in" and visible and #writes == 4)
state = "wet"
toggle()
assert(state == "fading-out" and visible)
state = "dry"
update(1 / 60)
assert(state == "dry" and not visible and #writes == 6)
update(1 / 60)
assert(#writes == 6)
