-- The body graph owns the motion. Its events drive the chair, sash and hand props.
local seatedChairEvent
local function new_room_seated_actions(host, routes, selectMotion)
    local steps, step, elapsed
    local windowOpen = false
    local savedExpressions
    local face = assert(host:find("heroine-face"))
    local camera = assert(host:find("exchange-node-17948423897005466-332"))
    local gazeParts = {"heroine-body", "heroine-face", "heroine-hair", "heroine-jacket",
                       "exchange-node-17948423897005445-329", "exchange-node-17948423897004690-226"}

    local function beginLook()
        savedExpressions = {}
        for _, id in ipairs(gazeParts) do
            local part = assert(host:find(id))
            savedExpressions[id] = part:get("azure.animator", "expression")
        end
    end

    local function lookAtCamera()
        local duration = steps[step].seconds
        local weight = math.min(1, elapsed / .35, (duration - elapsed) / .35)
        local focus = camera:get("azure.transform", "translation")
        local target = string.format("[%.6f,%.6f,%.6f]", focus[1], focus[2], focus[3])
        local clock = string.format('"clipLayerTimes":{"LookScale":%.8f}', weight / 3)
        local gaze = room_seated_gaze:gsub("TARGET", target):gsub("ANGLE", string.format("%.6f", weight * 12))
        for _, id in ipairs(gazeParts) do
            if id ~= "heroine-face" then
                host:find(id):set("azure.animator", "expression", "{" .. clock .. "}")
            end
        end
        face:set("azure.animator", "expression", gaze:sub(1, -2) .. "," .. clock .. "}")
    end

    local function advance()
        step = step + 1
        local cue = steps[step]
        if cue then
            -- A zero-time chair cue must enter the same presentation frame as its actor.
            seatedChairEvent = cue.event
            if cue.chair then
                host:find("exchange-node-17948423897005421-326"):set("azure.animator", "state", cue.chair)
            end
            if cue.state then selectMotion(cue.state) end
            return
        end
        if savedExpressions then
            for id, expression in pairs(savedExpressions) do
                host:find(id):set("azure.animator", "expression", expression)
            end
            savedExpressions = nil
        else
            selectMotion("idle")
        end
        steps = nil
    end

    return function(dt)
        if steps then
            elapsed = elapsed + dt
            while steps and elapsed >= steps[step].seconds do
                elapsed = elapsed - steps[step].seconds
                advance()
            end
        else
            for _, route in ipairs(routes) do
                if host:pressed(route.input) then
                    steps = route.steps
                    if route.close then
                        if windowOpen then steps = route.close end
                        windowOpen = not windowOpen
                    end
                    if route.gaze then beginLook() end
                    step, elapsed = 0, 0
                    advance()
                    break
                end
            end
        end
        if savedExpressions then lookAtCamera() end
        return steps ~= nil
    end
end
