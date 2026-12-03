-- Route authored cues on a source animation's clock to scene animators.
local function valid_time(value)
    return type(value) == "number" and value >= 0 and value < math.huge
end

local function valid_name(value)
    return type(value) == "string" and value ~= ""
end

function new_prop_event_track(host, actions)
    local targets, routes = {}, {}
    for action, events in pairs(actions) do
        assert(valid_name(action) and #events > 0, "Expected a named prop action with cues")
        local route, last_time = {}, -1
        for _, event in ipairs(events) do
            assert(valid_time(event.time) and event.time >= last_time, "Unordered prop cue time in " .. action)
            assert(valid_name(event.node) and valid_name(event.state), "Prop cue needs a node and state")
            assert(event.restart == nil or (valid_name(event.restart) and event.restart ~= event.state),
                "Restart must name a distinct animator state")
            local target = targets[event.node]
            if not target then
                target = assert(host:find(event.node), "Missing prop node: " .. event.node)
                assert(target:has("azure.animator"), "Prop node has no animator: " .. event.node)
                targets[event.node] = target
            end
            route[#route + 1] = {time=event.time, target=target, node=event.node, state=event.state, restart=event.restart}
            last_time = event.time
        end
        routes[action] = route
    end

    local track, active, route, last_time, next_cue = {}, nil, nil, 0, 1

    function track:begin(action)
        route = assert(routes[action], "Unknown prop action: " .. tostring(action))
        active, last_time, next_cue = {}, 0, 1
        return active
    end

    function track:advance(token, time)
        if active == nil or token ~= active then return 0 end
        assert(valid_time(time), "Expected finite nonnegative prop cue time")
        assert(time + 1e-9 >= last_time, "Prop cue clock moved backwards")
        last_time = math.max(time, last_time)
        local first = next_cue
        local event = route[next_cue]
        while event and event.time <= last_time + 1e-9 do
            local state = event.state
            if event.target:get("azure.animator", "state") == state then
                state = assert(event.restart, "Prop cue needs a restart state on node: " .. event.node)
            end
            event.target:set("azure.animator", "state", state)
            next_cue = next_cue + 1
            event = route[next_cue]
        end
        return next_cue - first
    end

    function track:cancel(token)
        if active == nil or token ~= active then return false end
        active, route = nil, nil
        return true
    end

    return track
end

-- Bind authored actions to one actor clock and its co-playing scene nodes.
function new_bound_action_player(host, actor_nodes, idle, actions)
    local actors, routes, by_state, gates, interrupts = {}, {}, {}, {}, {}
    for _, node in ipairs(actor_nodes) do
        local actor = assert(host:find(node), "Missing actor node: " .. node)
        assert(actor:has("azure.animator"), "Actor node has no animator: " .. node)
        assert(not actor:get("azure.animator", "locomotion"), "Bound action requires a fixed-rate actor: " .. node)
        actors[#actors + 1] = actor
    end
    assert(#actors > 0, "Expected at least one actor node")
    for _, action in ipairs(actions) do
        routes[action.state], by_state[action.state] = action.events, action
        local allowed = {}
        for _, previous in ipairs(action.interrupts or {}) do
            assert(previous ~= action.state and not allowed[previous], "Expected distinct interruptible actions")
            allowed[previous] = true
        end
        interrupts[action.state] = allowed
        local requirements, bound = action.requires, {}
        gates[action.state] = bound
        if requirements then
            assert(type(requirements) == "table", "Expected a prop condition or a list of conditions")
            if requirements.node ~= nil then requirements = {requirements} end
            assert(#requirements > 0, "Expected at least one prop condition")
            local seen = {}
            for _, required in ipairs(requirements) do
                assert(type(required) == "table" and valid_name(required.node)
                    and type(required.states) == "table" and #required.states > 0,
                    "Expected a prop node and allowed states")
                assert(not seen[required.node], "Duplicate required prop node: " .. required.node)
                seen[required.node] = true
                local target = assert(host:find(required.node), "Missing required prop node: " .. required.node)
                assert(target:has("azure.animator"), "Required prop node has no animator: " .. required.node)
                local allowed = {}
                for _, state in ipairs(required.states) do
                    assert(valid_name(state) and not allowed[state], "Expected distinct allowed prop states")
                    allowed[state] = true
                end
                bound[#bound + 1] = {target=target, allowed=allowed}
            end
        end
    end
    for _, allowed in pairs(interrupts) do
        for previous in pairs(allowed) do assert(by_state[previous], "Unknown interruptible action: " .. previous) end
    end

    local track = new_prop_event_track(host, routes)
    local player, active, token, age, settling = {}, nil, nil, 0, 0

    function player:is_settled()
        if active or settling > 0 then return false end
        for _, actor in ipairs(actors) do
            if actor:get("azure.animator", "state") ~= idle then return false end
        end
        return true
    end

    function player:request(state)
        local action = assert(by_state[state], "Unknown bound action: " .. tostring(state))
        if settling > 0 or (active and not interrupts[state][active.state]) then return false end
        for _, gate in ipairs(gates[state]) do
            if not gate.allowed[gate.target:get("azure.animator", "state")] then return false end
        end
        for _, actor in ipairs(actors) do
            local expected = active and active.state or idle
            if actor:get("azure.animator", "state") ~= expected then return false end
        end
        if active then track:cancel(token) end
        token, age, active = track:begin(action.state), 0, action
        for _, actor in ipairs(actors) do
            actor:set("azure.animator", "state", action.state)
        end
        track:advance(token, age)
        return true
    end

    function player:update(delta)
        settling = math.max(settling - delta, 0)
        if active then
            for _, actor in ipairs(actors) do
                if actor:get("azure.animator", "state") ~= active.state then
                    track:cancel(token)
                    settling, active = active.blendSeconds, nil
                    break
                end
            end
        end
        for _, action in ipairs(actions) do
            if host:pressed(action.input) and self:request(action.state) then break end
        end
        if active then
            age = math.min(active.afterSeconds, age + delta)
            track:advance(token, age)
        end
    end

    return player
end
