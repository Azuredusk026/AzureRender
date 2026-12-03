local dusk = {0, -50, 12}
local morning, use_dusk

init = function()
    morning = self:get("azure.transform", "rotation")
    use_dusk = false
end

update = function(_delta)
    if self:pressed("room-toggle-daylight") then
        use_dusk = not use_dusk
        self:set("azure.transform", "rotation", use_dusk and dusk or morning)
    end
end
