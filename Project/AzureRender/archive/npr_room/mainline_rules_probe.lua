local function verifyStoryRules(label, initial, musicEligibility, report)
    local saved = initial
    local visible, text = {}, {}
    local action, clock = nil, "20261231235959"
    local host = {
        read_save = function(_, slot) return saved[slot] end,
        try_write_save = function(_, slot, value) saved[slot] = value; return true end,
        local_datetime = function() return clock end,
        ui_text = function(_, id, value) text[id] = value end,
        ui_visible = function(_, id, value) visible[id] = value end,
        ui_value = function() return "" end,
        ui_set_value = function() end,
        pressed = function(_, id) return id == action end,
    }
    self = host
    work_reward_config.readMainEpisode = function() return completed_room_main_episode(host, room_main_groups) end
    work_reward_config.readMainEpisode = function()
        return completed_room_main_episode(host, room_main_groups)
    end
    local calendar = new_work_calendar()
    local progress = new_story_progress(host, room_story_chapters)
    local pending, voices, topic = nil, nil, 0
    local beginnings, finishes = 0, 0
    local driver = {
        begin = function() beginnings = beginnings + 1 end,
        finish = function(_, chapter, replay, complete)
            assert(not replay and complete and saved["room-unlocks"][2][#saved["room-unlocks"][2]] == chapter.group)
            finishes = finishes + 1
        end,
        motion = function() end,
        clear = function() pending = nil end,
        reveal = function() end,
        textReady = function() return true end,
        text = function(_, row)
            if row.audioGuid then
                assert(row.asset and row.sampleRate > 0 and row.frames > 0, row.row)
                voices[#voices + 1] = row.row
            end
        end,
        effect = function() end,
        choices = function(_, rows)
            pending = 1
            if rows[1].row == 53 then
                topic = topic + 1
                assert(topic <= #rows)
                pending = topic
            end
        end,
    }
    local story = new_room_story(driver, progress)
    local episodes = completed_room_main_episode(host, room_main_groups)
    local first = saved["room-unlocks"] and (#saved["room-unlocks"][2] + 1) or 1
    assert(first == 1 or (first == 10 and episodes == 8))
    local info = {gameSeconds = 0, splitVerified = false, usedDay = 0}
    local function advance(seconds)
        for _ = 1, seconds * 4 do calendar:advance(.25, true) end
    end
    local function earn(seconds)
        if not info.splitVerified then
            local previous = calendar:timeFor("20261231")
            local following = calendar:timeFor("20270101")
            advance(1)
            clock = "20270101000000"
            advance(seconds - 1)
            assert(calendar:settle())
            assert(math.abs(calendar:timeFor("20261231") - previous - 1) < 1e-7)
            assert(math.abs(calendar:timeFor("20270101") - following - seconds + 1) < 1e-7)
            info.splitVerified = true
            info.usedDay = seconds - 1
        else
            if info.usedDay + seconds > 84000 then
                clock = "20270102000000"
                info.usedDay = 0
            end
            advance(seconds)
            info.usedDay = info.usedDay + seconds
            assert(calendar:settle())
        end
        info.gameSeconds = info.gameSeconds + seconds
    end
    local firstTrackCount, firstHasEnding = musicEligibility(saved["room-unlocks"])
    assert(firstTrackCount == 42 and not firstHasEnding)
    for i = first, #room_story_chapters do
        local chapter = room_story_chapters[i]
        local before = calendar:progress()
        local level, experience, points = table.unpack(before)
        assert(not progress:canStart(chapter, chapter.unlockLevel - 1, false))
        assert(not progress:canStart(chapter, level, true))
        local future = room_story_chapters[i + 1]
        if future then assert(not progress:canStart(future, future.unlockLevel, false)) end
        local seconds = 0
        if level < chapter.unlockLevel then
            assert(level + 1 == chapter.unlockLevel)
            assert(progress:nextChapter(level) == nil)
            local threshold = work_reward_config.levelThresholds[level]
            local rule = work_reward_config.exp
            local pointsRule = work_reward_config.points
            seconds = math.ceil((threshold - experience) * rule.minutes * 60 / rule.perBlock + .25)
            earn(seconds)
            local after = calendar:progress()
            assert(after[1] == chapter.unlockLevel)
            local expectedRemainder = experience + (seconds / 60) * rule.perBlock / rule.minutes - threshold
            if level == 31 then expectedRemainder = 0 end
            assert(math.abs(after[2] - expectedRemainder) < 1e-7, chapter.group)
            assert(after[3] - points == math.floor((seconds / 60) * pointsRule.perBlock / pointsRule.minutes))
            assert(saved["work-calendar"][4] == 0)
        end
        local after = calendar:progress()
        if chapter.group == "main_31" then
            assert(after[1] == 32 and completed_room_main_episode(host, room_main_groups) == 30)
            assert(settle_work_reward(work_reward_config, after, 180, 30)[1] == 32)
            assert(settle_work_reward(work_reward_config, after, 180, 30)[2] == 0)
        end
        voices = {}
        assert(story:start(chapter, after[1], false, true))
        for _ = 1, 60000 do
            local state = story:state()
            if state == "idle" then break end
            local input
            if state == "script" then input = "script"
            elseif state == "choice" or state == "loop" then input = pending
            end
            story:update(.25, input)
        end
        assert(story:state() == "idle" and progress:canStart(chapter, after[1], true), chapter.group)
        if future then assert(select(1, musicEligibility(saved["room-unlocks"])) == 42) end
        report:write(label, "\t", chapter.group, "\t", tostring(seconds), "\t", tostring(after[1]), "\t",
                     tostring(after[3]), "\t", table.concat(voices, ","), "\n")
    end
    assert(beginnings == finishes and finishes == #room_story_chapters - first + 1)
    assert(info.splitVerified and completed_room_main_episode(host, room_main_groups) == 32)
    assert(calendar:progress()[1] == 33)
    assert(progress:nextChapter(33) == nil)
    local tracks, ending = musicEligibility(saved["room-unlocks"])
    assert(tracks == 43 and ending)
    local player = new_story_player(host, room_story_chapters, {}, function() return "En" end,
        function() return calendar:progress()[1] end, {update = function() end}, {})
    local function click(id)
        action = "opening-story-" .. id
        player:update(0, true, false)
        action = nil
    end
    click("log")
    for page = 1, 6 do
        local firstEntry, lastEntry = (page - 1) * 6 + 1, math.min(page * 6, #room_story_chapters)
        assert(visible["opening-story-log-previous"] == (page > 1))
        assert(visible["opening-story-log-next"] == (page < 6))
        for entry = 1, #room_story_chapters do
            assert(visible["opening-story-replay-" .. entry] == (entry >= firstEntry and entry <= lastEntry))
        end
        if page < 6 then click("log-next") end
    end
    click("log-previous")
    assert(visible["opening-story-replay-30"] and not visible["opening-story-replay-31"])
    clock = "20270101001500"
    calendar:update_month_view(false)
    assert(text["calendar-month"] == "2027-01")
    action = "calendar-prev-month"
    calendar:update_month_view(false)
    assert(text["calendar-month"] == "2026-12")
    action = "calendar-next-month"
    calendar:update_month_view(false)
    assert(text["calendar-month"] == "2027-01")
    report:write(label, "\tfinal\t", tostring(info.gameSeconds), "\t33\t",
                 tostring(calendar:progress()[3]), "\t43\t6\t3\n")
end
