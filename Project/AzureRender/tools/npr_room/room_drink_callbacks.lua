function new_room_drink_callbacks(host, config, random)
    local amount = random(0, config.capacity)
    local ice = amount == config.capacity and random(1, 100) <= config.coldChance and config.meltSeconds or 0
    local nextCue = {}

    local function queueCue(name, pool)
        if ice <= 0 then return "ice-audio-inactive" end
        local index = 1
        if #pool > 1 then
            -- The two-entry source shuffle disallows a repeated boundary item.
            index = nextCue[name] or random(1, 2)
            nextCue[name] = 3 - index
        end
        local id = pool[index]
        local emitter = assert(host:find(id))
        if emitter:audio_playing() then return "ice-audio-already-playing", id end
        if emitter:try_audio_play() then return "ice-audio-start-queued", id end
        return "ice-audio-unavailable", id
    end

    return {
        tick = function(dt)
            ice = math.max(0, ice - dt)
        end,
        dispatch = function(event)
            local name = event[1]
            local pool = config.cues[name]
            if pool then return queueCue(name, pool) end
            local action = config.actions[name]
            if not action then return nil end
            local previous = amount
            if action == "drink" then
                amount = math.max(0, amount - 1)
            elseif action == "hot" and amount == 0 then
                amount, ice = config.capacity, 0
            end
            local status = previous == amount and "drink-state-unchanged" or "drink-state-changed"
            return status, {previous, amount, ice > 0}
        end,
    }
end
