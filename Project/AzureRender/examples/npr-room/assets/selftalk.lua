function new_self_talk_clock(config, random)
    random = random or math.random
    local clock = {}
    local resetAt, nextAt, count, pending = nil, nil, 0, false
    local day, seen, workedDay = nil, {}, {}
    local workSeconds, segment = 0, 0
    local nextMidnight, nextLongWork

    function clock:work(seconds)
        if seconds > 0 then
            segment = segment + seconds
        elseif segment > 0 then
            workSeconds, segment = workSeconds + math.ceil(segment), 0
        end
    end

    function clock:restart(stamp)
        nextAt = room_timestamp_seconds(stamp) + config.min + random() * (config.max - config.min)
        pending = false
    end

    local function special(stamp)
        local date = stamp:sub(1, 8)
        if day ~= date then day, seen, workedDay = date, {}, {} end
        local hour, minute = tonumber(stamp:sub(9, 10)), tonumber(stamp:sub(11, 12))
        local first = ({[7]=1, [12]=2, [17]=3, [0]=4})[hour]
        if first and (first == 4 or minute < 30) then
            local available = not seen[first] or (first == 4 and not seen[5])
            if available and random() * 100 <= 20 then
                local episode = first
                if first == 4 then
                    episode = nextMidnight or (3 + random(2))
                    nextMidnight = 9 - episode
                end
                seen[episode] = true
                return "clock", episode
            end
        end
        local hours = workSeconds / 3600
        local tier
        if hours >= 10 and hours < 15 then tier = 3
        elseif hours >= 5 and hours < 6 then tier = 2
        elseif hours >= 2 and hours < 3 then tier = 1 end
        if tier and not workedDay[tier] and random() * 100 <= 20 then
            workedDay[tier] = true
            if tier < 3 then return "worked", tier end
            local episode = nextLongWork or (2 + random(2))
            nextLongWork = 7 - episode
            return "worked", episode
        end
        return "regular"
    end

    function clock:take(stamp, resting, available, enabled)
        if not resting then
            resetAt = nil
            return nil
        end
        local now = room_timestamp_seconds(stamp)
        if not resetAt then
            resetAt, count = now, 0
            self:restart(stamp)
        end
        if enabled == false or count >= config.limit or now - resetAt < config.reset or now < nextAt then return nil end
        if not pending then pending = random(100) <= config.probability end
        if not pending or not available then return nil end
        count = count + 1
        self:restart(stamp)
        return special(stamp)
    end
    return clock
end

function new_room_self_talk(host, config, translate, random)
    local clock = new_self_talk_clock(config.timing, random)
    local slot = "room-self-talk"
    local saved = host:read_save(slot)
    local enabled = not (type(saved) == "table" and saved[1] == 1 and saved[2] == false)
    local redraw, previousBusy = true, false
    local selfTalk = {banks=config.banks}

    function selfTalk:interrupted() previousBusy = true end
    function selfTalk:work(seconds) clock:work(seconds) end
    function selfTalk:menu(changed)
        if host:pressed("self-talk-filter") then
            local value = host:read_save(slot)
            local writable = value == nil or (type(value) == "table" and value[1] == 1 and type(value[2]) == "boolean")
            if writable and host:try_write_save(slot, {1, not enabled}) then
                enabled = not enabled
                host:ui_text("self-talk-status", "")
            else
                host:ui_text("self-talk-status", translate(config.labels.error))
            end
            redraw = true
        end
        if redraw or changed then
            host:ui_text("self-talk-filter", translate(config.labels.title) .. " · " .. translate(enabled and config.labels.off or config.labels.on))
            redraw = false
        end
    end
    function selfTalk:take(resting, busy)
        local stamp = host:local_datetime()
        selfTalk.hour = tonumber(stamp:sub(9, 10))
        if previousBusy and not busy then clock:restart(stamp) end
        previousBusy = busy
        return clock:take(stamp, resting, not busy, enabled)
    end
    return selfTalk
end
