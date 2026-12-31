function update(dt)
    if self:pressed("lighting-cycle") then
        local index = self:get("azure.lighting-selector", "index")
        self:set("azure.lighting-selector", "index", (index + 1) % LEVEL_COUNT)
    end
end
