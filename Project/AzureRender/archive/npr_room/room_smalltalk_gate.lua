-- A single selector owns the lottery, interval and most recent episode for this visit.
function new_room_conversation_gate(host, config, random)
    local selector = new_break_smalltalk_selector(host, config.rules, config.interval, random)
    local episodes, pending, started = {}, nil, false
    local achievements = roomInteractionAchievements(host)
    local gate = {}
    local slot = "room-last-visit"
    local function leap(year)
        return year % 4 == 0 and (year % 100 ~= 0 or year % 400 == 0)
    end
    local function valid(stamp)
        if type(stamp) ~= "string" or #stamp ~= 14 or not stamp:match("^%d+$") then return false end
        local y, m, d = tonumber(stamp:sub(1,4)), tonumber(stamp:sub(5,6)), tonumber(stamp:sub(7,8))
        local days = {31, leap(y) and 29 or 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31}
        return y > 0 and days[m] and d >= 1 and d <= days[m] and tonumber(stamp:sub(9,10)) < 24
            and tonumber(stamp:sub(11,12)) < 60 and tonumber(stamp:sub(13,14)) < 60
    end
    local function event(stamp, completed)
        local date = stamp:sub(1,8)
        if date == "20251225" or (date == "20260401" and completed >= 3) then return true end
        local birthday = host:read_save("profile-birthday")
        if type(birthday) ~= "table" or birthday[1] ~= 1 or #birthday ~= 3 then return false end
        local month, day = birthday[2], birthday[3]
        if month == 2 and day == 29 and not leap(tonumber(date:sub(1,4))) then month, day = 3, 1 end
        return month == tonumber(date:sub(5,6)) and day == tonumber(date:sub(7,8))
    end
    local function nextDay()
        local stamp, previous = host:local_datetime(), host:read_save(slot)
        if not valid(stamp) then return end
        if previous ~= nil then
            if type(previous) ~= "table" or #previous ~= 2 or previous[1] ~= 1 or not valid(previous[2]) then return end
            if previous[2] >= stamp or previous[2]:sub(1,8) == stamp:sub(1,8) then return end
        end
        if host:try_write_save(slot, {1, stamp}) and previous then return stamp end
    end

    function gate:register(authored)
        for _, item in ipairs(config.chapters) do
            assert(not authored[item.group])
            episodes[item.group], authored[item.group] = item, item
        end
    end

    function gate:choose(history)
        local first = not started
        started = true
        local clicked = host:pressed("room-voice-talk")
        local today = first and nextDay()
        if not today and not clicked then return end
        local played = history()
        if not played or not played.tutorial_01 then return end
        local completed = 0
        while room_main_groups[completed+1] and played[room_main_groups[completed+1]] do
            completed = completed + 1
        end
        if completed == 30 or completed == 31 then return end
        if today and not event(today, completed) then
            pending = episodes[selector:choose(played, config.catHeadphones, "GameStart")]
        end
        if not pending and clicked then
            pending = episodes[selector:choose(played, config.catHeadphones, "Break")]
        end
        return pending
    end

    function gate:canStart(chapter)
        return chapter == pending and episodes[chapter.group] == chapter
    end
    function gate:begin(chapter)
        assert(self:canStart(chapter))
        selector:started()
    end
    function gate:award(chapter)
        local key = config.awards[chapter.group]
        return self:canStart(chapter) and (not key or achievements:once(key))
    end
    function gate:finish(chapter, completed)
        if completed then selector:finished(chapter.group) end
        pending = nil
    end
    return gate
end
