function new_room_voice(translate, playTimed, idleFace, selfTalk)
    translate = translate or function(text) return text end
    local timer = self
    local source = assert(timer:find("room-voice"))
    local current, delay, hold, fallback
    local visible = true
    local expressing = false
    local pools = {}
    local achievements = new_room_achievements and new_room_achievements(timer)

    local function shuffled(pool)
        local order = pool.order
        for index = 1, #pool.lines do order[index] = index end
        for index = #order, 2, -1 do
            local other = math.random(index)
            order[index], order[other] = order[other], order[index]
        end
        if #order > 1 and order[#order] == pool.last then
            order[1], order[#order] = order[#order], order[1]
        end
    end

    local function poolFor(key, lines)
        if not pools[key] then
            pools[key] = {lines = lines, order = {}}
            shuffled(pools[key])
        end
        return pools[key]
    end

    local function phasePool(phase, rows, hour)
        hour = hour or tonumber(timer:local_datetime():sub(9, 10))
        local band = "night"
        if hour >= 6 and hour < 11 then band = "morning"
        elseif hour >= 11 and hour < 17 then band = "noon"
        elseif hour >= 17 and hour < 20 then band = "evening" end
        local general = poolFor(phase .. "-common", rows.common)
        if not rows[band] then
            if #general.order == 0 then shuffled(general) end
            return general
        end
        local timed = poolFor(phase .. "-" .. band, rows[band])
        if #general.order == 0 and #timed.order == 0 then
            shuffled(general)
            shuffled(timed)
        end
        if #general.order == 0 or (#timed.order > 0 and math.random(2) == 1) then return timed end
        return general
    end

    local function pop(pool)
        pool.last = table.remove(pool.order)
        return pool.lines[pool.last]
    end

    local function play(row, expression)
        current = row
        if current.bodyMotion then
            local line = {asset = current[1], text = current[2], seconds = current[3],
                          bodyMotion = current.bodyMotion, animationCue = current.animationCue,
                          speakBeforeMotion = current.speakBeforeMotion}
            current = nil
            return playTimed(line)
        end
        if idleFace and expression and current.faceMotion then
            expressing = true
            idleFace:begin({category=8}, false)
            idleFace:expression(current)
        end
        delay = current[4]
        fallback = nil
    end
    local function selectResponse(working, resting)
        local pool
        if working then
            pool = phasePool("work", work_responses)
            if achievements then achievements:once("TALK_WORKING_COUNT") end
        elseif resting then
            pool = phasePool("break", rest_responses)
            if achievements then achievements:once("TALK_BREAKING_COUNT") end
        else
            pool = poolFor("idle", responses)
            if #pool.order == 0 then shuffled(pool) end
        end
        return play(pop(pool), not working and not resting)
    end

    local function start()
        source:set("azure.audio-source", "asset", current[1])
        if not source:try_audio_play() then fallback = current[3] end
        timer:ui_text("room-voice-line", translate(current[2]))
        timer:ui_visible("room-voice-caption", true)
    end

    return function(dt, idle, choiceActive, languageChanged, working, resting)
        local canWork = working == true and work_responses ~= nil
        local canRest = resting == true and rest_responses ~= nil
        local available = idle or canWork or canRest
        if available ~= visible then
            visible = available
            timer:ui_visible("room-voice-talk", visible)
        end
        local clicked = not current and available and not choiceActive and timer:pressed("room-voice-talk")
        local bank, episode
        if selfTalk then bank, episode = selfTalk:take(idle or canRest, current ~= nil or choiceActive or clicked) end
        if clicked then
            if selectResponse(canWork, canRest) then return true end
        elseif bank then
            local row
            if bank == "regular" then row = pop(phasePool("self", selfTalk.banks, selfTalk.hour))
            else row = selfTalk.banks[bank][episode] end
            if play(row, false) then return true end
        end
        if not current then
            if idleFace then idleFace:update(dt) end
            return false
        end
        if languageChanged and not delay then timer:ui_text("room-voice-line", translate(current[2])) end
        if delay then
            delay = delay - dt
            if delay <= 0 then delay = nil; start() end
        elseif hold then
            hold = hold - dt
            if hold <= 0 then
                if expressing then
                    idleFace:finish()
                    expressing = false
                end
                current, hold = nil, nil
                timer:ui_visible("room-voice-caption", false)
            end
        elseif fallback then
            fallback = math.max(0, fallback - dt)
            if fallback == 0 then fallback, hold = nil, current[5] end
        elseif not source:audio_playing() and source:audio_position() >= current[3] then
            hold = current[5]
        end
        if expressing then idleFace:voice(current.moveMouth and not delay and source:audio_playing()) end
        if idleFace then idleFace:update(dt) end
        return current ~= nil
    end
end
