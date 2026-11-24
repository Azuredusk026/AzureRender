function new_break_smalltalk_selector(host, rules, intervalSeconds, random)
    random = random or math.random
    local lastStart, lastGroup
    local selector = {}
    local function now()
        local stamp = host:local_datetime()
        local year, month = tonumber(stamp:sub(1, 4)), tonumber(stamp:sub(5, 6))
        -- Count whole days with March first so leap day ends the preceding year.
        if month < 3 then year, month = year - 1, month + 12 end
        local days = 365 * year + year // 4 - year // 100 + year // 400
            + (153 * (month - 3) + 2) // 5 + tonumber(stamp:sub(7, 8))
        return days * 86400 + tonumber(stamp:sub(9, 10)) * 3600 + tonumber(stamp:sub(11, 12)) * 60
            + tonumber(stamp:sub(13, 14))
    end
    function selector:started() lastStart = now() end
    function selector:finished(group) lastGroup = group end
    function selector:choose(played, catHeadphones)
        if lastStart and now() - lastStart < intervalSeconds then return nil end
        local unseen, seen, score = {}, {}, nil
        for _, rule in ipairs(rules) do
            local already = played[rule.group]
            if rule.group ~= lastGroup and (rule.unlock == "None" or played[rule.unlock])
                and (rule.timing == "Break" or rule.timing == "GameStartAndBreak")
                and (rule.content == "None" or (rule.content == "SmallTalk_CatHeadphone" and already and catHeadphones)) then
                score = score or random() * 100
                if score <= (already and rule.seen or rule.unseen) then
                    local list = already and seen or unseen
                    list[#list + 1] = rule.group
                end
            end
        end
        local matches = #unseen > 0 and unseen or seen
        if #matches > 0 then return matches[random(#matches)] end
    end
    return selector
end

function new_room_smalltalk(host, config, speeds, language, selectMotion, random)
    local chapter = config.chapter
    local selector = new_break_smalltalk_selector(host, config.rules, config.interval, random)
    local progress = new_story_progress(host, {chapter})
    local achievements = new_room_achievements(host)
    local function history()
        local saved = host:read_save("room-unlocks")
        if type(saved) ~= "table" or saved[1] ~= 1 or type(saved[2]) ~= "table" then return nil end
        local played = {}
        for _, group in ipairs(saved[2]) do played[group] = true end
        return played
    end
    local gate = {}
    function gate:canStart(candidate) return candidate == chapter end
    function gate:complete(candidate)
        if not achievements:once("SMALL_TALK_HEATSTROKE") or not progress:complete(candidate) then return false end
        selector:finished(candidate.group)
        return true
    end
    local play = new_room_spoken_story(host, config.states, speeds, language, selectMotion, gate)
    local previousBirthday = false
    return function(dt, available, changed, birthdayActive)
        if birthdayActive and not previousBirthday then selector:started() end
        previousBirthday = birthdayActive
        if play:idle() then
            if not available or not host:pressed("room-voice-talk") then return false end
            local played = history()
            if not played or selector:choose(played, false) ~= chapter.group then return false end
            if not play:start(chapter) then return false end
            selector:started()
        end
        play:update(dt, changed)
        return true
    end
end
