local config = {
    dawn_hour = 6,
    dusk_hour = 18,
    blend_seconds = 0.5,
    clock_poll_seconds = 1,
}
local slot = "room-daylight"
local phases = {[0] = "morning", [1] = "dusk"}
local transitions = {[0] = "brightening", [1] = "dimming"}
local backdrop, morning, dusk, mode, writable, wanted, target, current, clock_wait

local function clock_phase()
    local hour = tonumber(self:local_datetime():sub(9, 10))
    return hour >= config.dawn_hour and hour < config.dusk_hour and 0 or 1
end

local function restore()
    local saved = self:read_save(slot)
    if saved == nil then return "manual", 0, true end
    if type(saved) == "table" and saved[1] == 1 then
        if saved[2] == "automatic" then return "automatic", clock_phase(), true end
        if saved[2] == "manual" then
            if saved[3] == "morning" then return "manual", 0, true end
            if saved[3] == "dusk" then return "manual", 1, true end
        end
    end
    return "manual", 0, false
end

local function apply_rotation()
    local rotation = {}
    for axis, value in ipairs(morning) do
        rotation[axis] = value + (dusk[axis] - value) * current
    end
    self:set("azure.transform", "rotation", rotation)
end

init = function()
    backdrop = assert(self:find("room-window-dusk"))
    morning = assert(self:find("room-daylight-morning")):get("azure.transform", "rotation")
    dusk = assert(self:find("room-daylight-dusk")):get("azure.transform", "rotation")
    mode, wanted, writable = restore()
    current, target, clock_wait = wanted, wanted, config.clock_poll_seconds
    backdrop:set("azure.animator", "state", phases[target])
    apply_rotation()
end

update = function(dt)
    if self:pressed("room-toggle-daylight") then
        local next_phase = 1 - wanted
        if writable and self:try_write_save(slot, {1, "manual", phases[next_phase]}) then
            mode, wanted = "manual", next_phase
        end
    elseif self:pressed("room-auto-daylight") and mode ~= "automatic" then
        if writable and self:try_write_save(slot, {1, "automatic"}) then
            mode, wanted, clock_wait = "automatic", clock_phase(), config.clock_poll_seconds
        end
    end

    if mode == "automatic" then
        clock_wait = clock_wait - dt
        if clock_wait <= 0 then wanted, clock_wait = clock_phase(), config.clock_poll_seconds end
    end

    if current == target and target ~= wanted and backdrop:get("azure.animator", "state") == phases[target] then
        target = wanted
        backdrop:set("azure.animator", "state", transitions[target])
    end
    if current ~= target then
        local step = dt / config.blend_seconds
        if math.abs(current - target) <= step + 1e-9 then
            current = target
        else
            current = current + (target == 1 and step or -step)
        end
        apply_rotation()
    end
end
