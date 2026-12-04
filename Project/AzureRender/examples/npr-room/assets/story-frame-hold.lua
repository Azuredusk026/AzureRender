function new_story_frame_hold(host)
    local source = host:find("opening-story-frame-hold")
    if not source then return end
    local hold = {}
    local now, releaseAt, pending = 0, nil, {}

    local function request(active)
        source:set("azure.screen-frame-hold", "active", active)
    end

    function hold:finish()
        now, releaseAt, pending = 0, nil, {}
        request(false)
    end

    function hold:begin()
        self:finish()
    end

    function hold:effect(row, delay)
        if row.command ~= "CameraStop_1" then return end
        local start = now + delay
        local index = #pending + 1
        while index > 1 and pending[index - 1].start > start do index = index - 1 end
        table.insert(pending, index, {start = start, seconds = row.holdSeconds})
    end

    function hold:update(dt)
        now = now + dt
        if releaseAt and releaseAt <= now + 1e-7 then
            releaseAt = nil
            request(false)
        end
        while pending[1] and pending[1].start <= now + 1e-7 do
            local nextHold = table.remove(pending, 1)
            releaseAt = nextHold.seconds >= 0 and nextHold.start + nextHold.seconds or nil
            request(true)
        end
    end

    return hold
end
