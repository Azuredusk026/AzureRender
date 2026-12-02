local rain, raining

init = function()
    rain = assert(self:find("room-window-rain"))
    raining = rain:get("azure.renderable", "visible")
end

update = function(_delta)
    if self:pressed("room-toggle-rain") then
        raining = not raining
        rain:set("azure.renderable", "visible", raining)
    end
end
