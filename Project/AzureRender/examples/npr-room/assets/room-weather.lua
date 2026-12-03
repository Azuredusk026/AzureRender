local rain, want_rain, visible

local function show(value)
    if visible == value then return end
    rain:set("azure.renderable", "visible", value)
    visible = value
end

init = function()
    rain = assert(self:find("room-window-rain"))
    local state = rain:get("azure.animator", "state")
    want_rain = state == "wet" or state == "fading-in"
    visible = rain:get("azure.renderable", "visible")
    show(state ~= "dry")
end

update = function(_delta)
    if self:pressed("room-toggle-rain") then want_rain = not want_rain end
    local state = rain:get("azure.animator", "state")
    if state == "dry" then
        show(want_rain)
        if want_rain then rain:set("azure.animator", "state", "fading-in") end
    elseif state == "wet" and not want_rain then
        rain:set("azure.animator", "state", "fading-out")
    end
end
