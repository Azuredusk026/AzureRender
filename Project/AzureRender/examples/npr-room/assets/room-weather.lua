local rain, want_rain, visible, writable
local slot = "room-weather"

local function show(value)
    if visible == value then return end
    rain:set("azure.renderable", "visible", value)
    visible = value
end

init = function()
    rain = assert(self:find("room-window-rain"))
    local state = rain:get("azure.animator", "state")
    local saved = self:read_save(slot)
    local valid = type(saved) == "table" and saved[1] == 1 and (saved[2] == "wet" or saved[2] == "dry")
    writable = saved == nil or valid
    if valid and saved[2] ~= state then
        state = saved[2]
        rain:set("azure.animator", "state", state)
    end
    want_rain = state == "wet" or state == "fading-in"
    visible = rain:get("azure.renderable", "visible")
    show(state ~= "dry")
end

update = function(_delta)
    if writable and self:pressed("room-toggle-rain")
        and self:try_write_save(slot, {1, want_rain and "dry" or "wet"}) then
        want_rain = not want_rain
    end
    local state = rain:get("azure.animator", "state")
    if state == "dry" then
        show(want_rain)
        if want_rain then rain:set("azure.animator", "state", "fading-in") end
    elseif state == "wet" and not want_rain then
        rain:set("azure.animator", "state", "fading-out")
    end
end
