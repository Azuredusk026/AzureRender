local state, visible, pressed = "dry", false, false
local saved, save_allowed = nil, true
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
    read_save = function(_, slot)
        assert(slot == "room-weather")
        return saved
    end,
    try_write_save = function(_, slot, value)
        assert(slot == "room-weather" and value[1] == 1)
        if not save_allowed then return false end
        saved = value
        return true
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
assert(saved[2] == "wet")
toggle()
assert(state == "fading-in" and visible and #writes == 2)
assert(saved[2] == "dry")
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

state, visible, saved = "dry", false, {1, "wet"}
init()
assert(state == "wet" and visible)
save_allowed = false
toggle()
assert(state == "wet" and visible and saved[2] == "wet")

state, visible, saved, save_allowed = "wet", true, {1, "dry"}, true
init()
assert(state == "dry" and not visible)

state, visible, saved = "wet", true, nil
init()
assert(state == "wet" and visible)
state, visible, saved = "dry", false, {2, "wet"}
init()
toggle()
assert(state == "dry" and not visible and saved[1] == 2)
