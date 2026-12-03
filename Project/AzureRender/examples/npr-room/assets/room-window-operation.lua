local player, glance

local function new_window_glance(host, sash, binding)
    local actors, parts = {}, {}
    for _, name in ipairs(binding.actors) do actors[#actors + 1] = assert(host:find(name)) end
    for _, part in ipairs(binding.look) do
        parts[#parts + 1] = {node = assert(host:find(part.node)), expression = part.expression}
    end

    local pending, elapsed = false, nil
    local duration, rise, fall = 0.9, 0.2, 0.3

    local function restore()
        if not elapsed then return end
        for _, part in ipairs(parts) do
            part.node:set("azure.animator", "expression", part.previousExpression)
            part.node:set("azure.animator", "expressionWeight", part.previousWeight)
        end
        elapsed = nil
    end

    return function(dt)
        local state = sash:get("azure.animator", "state")
        local moving = state == "opening" or state == "closing"
        if moving then pending = true end
        local idle = true
        for _, actor in ipairs(actors) do
            idle = idle and actor:get("azure.animator", "state") == "idle"
        end
        if moving or not idle then
            restore()
            return
        end
        if pending then
            pending, elapsed = false, 0
            for _, part in ipairs(parts) do
                local node = part.node
                part.previousExpression = node:get("azure.animator", "expression")
                part.previousWeight = node:get("azure.animator", "expressionWeight")
                node:set("azure.animator", "expression", part.expression)
            end
        end
        if not elapsed then return end
        elapsed = math.min(duration, elapsed + dt)
        if elapsed == duration then
            restore()
            return
        end
        local phase = math.min(elapsed / rise, 1, (duration - elapsed) / fall)
        local weight = phase * phase * (3 - 2 * phase)
        for _, part in ipairs(parts) do part.node:set("azure.animator", "expressionWeight", weight) end
    end
end

local function window_requirements(state, action)
    local requirements = {{node = "room-window-sash", states = {state}}}
    for _, requirement in ipairs(action.requires or {}) do
        requirements[#requirements + 1] = requirement
    end
    return requirements
end

function init()
    local binding = room_character_binding()
    local sash = assert(self:find("room-window-sash"))
    glance = new_window_glance(self, sash, binding)
    local opening = binding.opening or {
        duration = 0.8,
        events = {{time = 0.3, node = "room-window-sash", state = "opening"}}
    }
    local closing = binding.closing or {
        duration = 0.8,
        events = {{time = 0.3, node = "room-window-sash", state = "closing"}}
    }
    player = new_bound_action_player(self, binding.actors, "idle", {
        {
            input = "room-open-window",
            state = "reach-window",
            afterSeconds = opening.duration,
            blendSeconds = 0.12,
            requires = window_requirements("closed", opening),
            events = opening.events
        },
        {
            input = "room-open-window",
            state = "draw-window-shut",
            afterSeconds = closing.duration,
            blendSeconds = 0.12,
            requires = window_requirements("open", closing),
            events = closing.events
        }
    })
end

function update(dt)
    player:update(dt)
    glance(dt)
end
