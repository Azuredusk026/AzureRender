local function new_room_interaction_cues(host, catalog, achievements)
    local objects, tracks, recent = {}, {}, {}
    local context = {}
    local elapsed, lastVoice = 0, -math.huge
    local voicePlaying = {}
    local digits = {}
    local alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"
    for i = 1, #alphabet do digits[alphabet:byte(i)] = i - 1 end

    local function object(id)
        if not objects[id] then objects[id] = assert(host:find(id)) end
        return objects[id]
    end

    local function visibility(recipe)
        for _, id in ipairs(recipe.hide or {}) do object(id):set("azure.renderable", "visible", false) end
        for _, id in ipairs(recipe.show or {}) do object(id):set("azure.renderable", "visible", true) end
        return "interaction-visibility", recipe
    end

    local function key(axis, index)
        if type(axis) == "number" then return axis end
        local origin, step, codes, width, first, last = table.unpack(axis)
        local offset = (math.max(first, math.min(index, last)) - first) * width
        local decoded = 0
        for i = 1, width do decoded = decoded * 64 + digits[codes:byte(offset + i)] end
        return origin + step * decoded
    end

    local function authoredValue(keys, clock)
        if clock <= keys[1][1] then return keys[1][2] end
        if clock >= keys[#keys][1] then return keys[#keys][2] end
        local left, right = 1, #keys
        while right - left > 1 do
            local middle = (left + right) // 2
            if keys[middle][1] <= clock then left = middle else right = middle end
        end
        local a, b = keys[left], keys[right]
        if clock == a[1] then return a[2] end
        local span = b[1] - a[1]
        local phase = (clock - a[1]) / span
        local p2, p3 = phase * phase, phase * phase * phase
        local value = {}
        for axis, start in ipairs(a[2]) do
            local incoming, outgoing = b[3][axis], a[4][axis]
            value[axis] = start
            if type(incoming) == "number" and type(outgoing) == "number" then
                value[axis] = (2 * p3 - 3 * p2 + 1) * start + (p3 - 2 * p2 + phase) * outgoing * span
                    + (3 * p2 - 2 * p3) * b[2][axis] + (p3 - p2) * incoming * span
            end
        end
        return value
    end

    local function authoredRotation(value)
        local x, y, z, w = -value[1], -value[2], value[3], value[4]
        local n = math.sqrt(x*x + y*y + z*z + w*w)
        assert(n > 0, "Invalid authored interaction rotation")
        x, y, z, w = x/n, y/n, z/n, w/n
        return {math.deg(math.atan(2 * (w*x - y*z), 1 - 2 * (x*x + y*y))),
                math.deg(math.asin(math.max(-1, math.min(1, 2 * (x*z + w*y))))),
                math.deg(math.atan(2 * (w*z - x*y), 1 - 2 * (y*y + z*z)))}
    end

    local function sampleAuthored(clip, clock)
        for id, channels in pairs(clip.targets) do
            local target = object(id)
            for field, keys in pairs(channels) do
                local value = authoredValue(keys, clock)
                if field == "rotation" then
                    value = authoredRotation(value)
                elseif field == "translation" then
                    value = {value[1], value[2], -value[3]}
                end
                target:set("azure.transform", field, value)
            end
        end
    end

    local function sample(playing)
        local clip, clock = playing.clip, playing.clock
        if clip.authored then return sampleAuthored(clip, clock) end
        local index = math.min(math.floor(clock * 60) + 1, clip.count - 1)
        local from = (index - 1) / 60
        local to = index == clip.count - 1 and clip.seconds or index / 60
        local factor = math.max(0, math.min(1, (clock - from) / (to - from)))
        for id, channels in pairs(clip.targets) do
            local target = object(id)
            for field, axes in pairs(channels) do
                local value = {}
                for i, axis in ipairs(axes) do
                    local a, b = key(axis, index), key(axis, index + 1)
                    value[i] = a + (b - a) * factor
                end
                target:set("azure.transform", field, value)
            end
        end
    end

    local function tick(dt)
        elapsed = elapsed + dt
        for _, id in ipairs(catalog.voiceWatch or {}) do
            local playing = object(id):audio_playing()
            if playing and not voicePlaying[id] then lastVoice = elapsed end
            voicePlaying[id] = playing
        end
        for group, playing in pairs(tracks) do
            local seconds = playing.clip.seconds
            playing.clock = playing.clock + dt
            if playing.clip.loop then
                playing.clock = playing.clock % seconds
            elseif playing.clock >= seconds then
                playing.clock = seconds
                tracks[group] = nil
            end
            sample(playing)
        end
    end

    local function sound(name, recipe)
        if recipe.stop then
            for _, id in ipairs(recipe.nodes) do object(id):audio_stop() end
            return "interaction-audio-stop", recipe.nodes
        end
        if recipe.voiceGate and elapsed - lastVoice < 10 then return "interaction-voice-cooldown" end
        if recipe.probability and math.random(1, 100) > recipe.probability then return "interaction-voice-lottery" end
        for _, id in ipairs(recipe.nodes) do
            if object(id):audio_playing() then return "interaction-audio-already-playing" end
        end
        local choice = 1
        if #recipe.nodes > 1 then
            local last = recipe.noRepeat and recent[name] or nil
            choice = math.random(1, #recipe.nodes - (last and 1 or 0))
            if last and choice >= last then choice = choice + 1 end
            recent[name] = choice
        end
        local id = recipe.nodes[choice]
        if not object(id):try_audio_play() then return "interaction-audio-unavailable", id end
        if recipe.voice then lastVoice = elapsed end
        return "interaction-audio-start", id
    end

    local function dispatch(event)
        local name = event[1]
        local recipe = catalog.events[name]
        if not recipe then return nil end
        if recipe.context then
            local key = recipe.context
            if recipe.select then context[key] = recipe.select end
            local selection = recipe.bySource and recipe.bySource[event[2]] or context[key]
            recipe = recipe.options[selection]
            if not recipe then return "interaction-context-inactive" end
        end
        if recipe.show or recipe.hide then return visibility(recipe) end
        if recipe.achievement then
            if achievements and achievements:once(recipe.achievement) then
                return "interaction-achievement", recipe.achievement
            end
            return "interaction-achievement-unavailable"
        end
        if recipe.nodes then return sound(name, recipe) end
        if recipe.actor then
            local target = object(recipe.actor)
            local state = recipe.byArgument and recipe.byArgument[event[7]] or recipe.state
            if not state then return "interaction-argument-unsupported" end
            if recipe.makeVisible then target:set("azure.renderable", "visible", true) end
            local current = target:get("azure.animator", "state")
            target:set("azure.animator", "state", current == state and state .. "-restart" or state)
            return "interaction-actor", recipe.actor
        end
        local state = {clock = 0, clip = assert(catalog.clips[recipe.clip])}
        tracks[recipe.group] = state
        sample(state)
        return "interaction-transform", recipe.clip
    end

    return {dispatch = dispatch, tick = tick}
end
