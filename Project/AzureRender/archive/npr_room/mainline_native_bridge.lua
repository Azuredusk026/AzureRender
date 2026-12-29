local function runMainlineBridge(plan)
    local native = self
    local clockDate = plan.firstDate
    local function nextDay(date)
        local year, month, day = tonumber(date:sub(1, 4)), tonumber(date:sub(5, 6)), tonumber(date:sub(7, 8))
        day = day + 1
        if day > monthLength(year, month) then
            day = 1
            month = month + 1
            if month > 12 then year, month = year + 1, 1 end
        end
        return string.format("%04d%02d%02d", year, month, day)
    end

    local function savedPrefix(through)
        local current = assert(native:read_save("room-unlocks"))
        assert(current[1] == 1 and #current[2] == through, "Unexpected earned chapter count")
        for i, group in ipairs(current[2]) do
            assert(group == room_story_chapters[i].group, group)
        end
        return current
    end

    assert(#room_story_chapters == 33)
    savedPrefix(plan.fromIndex)
    local initial = assert(native:read_save("work-calendar"))
    assert(initial[1] == 2 and initial[4] == 0 and initial[3][1] == plan.fromLevel)
    work_reward_config.readMainEpisode = function()
        return completed_room_main_episode(native, room_main_groups)
    end
    self = {
        local_datetime = function() return clockDate .. "120000" end,
        read_save = function(_, slot) return native:read_save(slot) end,
        try_write_save = function(_, slot, value) return native:try_write_save(slot, value) end,
    }
    local calendar = new_work_calendar()
    self = native

    local progress = new_story_progress(native, room_story_chapters)
    local active
    local trace = {}
    local timelineState, initialIndex = "prepare", plan.fromIndex + 1
    local index = initialIndex
    local sourceVoices
    local pendingSeconds, seconds, previousPoints
    local driver = {
        begin = function(_, chapter) assert(chapter == active) end,
        clear = function() end,
        choices = function(_, rows) assert(#rows == 0, "A representative choice must use the formal entrance") end,
        motion = function() end,
        text = function(_, row)
            if row.audioGuid then sourceVoices[#sourceVoices + 1] = row.row end
        end,
        textReady = function() return true end,
        reveal = function() end,
        effect = function() end,
        finish = function(_, chapter, replay, completed)
            assert(chapter == active and not replay and completed)
        end,
    }
    local story = new_room_story(driver, progress)

    local function emit(completed)
        local rank = calendar:progress()
        trace[#trace + 1] = {active.group, completed, seconds, clockDate,
                            rank[1], rank[2], rank[3], rank[3] - previousPoints, sourceVoices}
    end

    local function finish()
        savedPrefix(plan.throughIndex)
        local history = assert(native:read_save("room-unlocks"))
        local ledger = assert(native:read_save("work-calendar"))
        assert(ledger[4] == 0 and #history[2] == plan.throughIndex)
        assert(native:try_write_save(plan.receipt, {1, history[2], ledger, trace, clockDate}))
        timelineState = "done"
    end

    local function proposedPlayback()
        local rank = calendar:progress()
        assert(rank[1] >= active.unlockLevel and progress:nextChapter(rank[1]) == active)
        if index > plan.throughIndex then
            assert(plan.earnNext and index == plan.throughIndex + 1)
            emit(false)
            finish()
        else
            assert(story:start(active, rank[1], false, true), active.group)
            timelineState = "story"
        end
    end

    local function prepare()
        if index > plan.throughIndex and not plan.earnNext then finish(); return end
        active = assert(room_story_chapters[index])
        savedPrefix(index - 1)
        sourceVoices = {}
        seconds = 0
        local rank, experience, points = table.unpack(calendar:progress())
        previousPoints = points
        assert(not progress:canStart(active, active.unlockLevel - 1, false))
        if rank < active.unlockLevel then
            assert(rank + 1 == active.unlockLevel)
            local rule = work_reward_config.exp
            local threshold = work_reward_config.levelThresholds[rank]
            seconds = math.ceil((threshold - experience) * rule.minutes * 60 / rule.perBlock + .25)
            assert(seconds > 0 and seconds < 12 * 3600)
            while calendar:timeFor(clockDate) + seconds > 84000 do clockDate = nextDay(clockDate) end
            pendingSeconds, timelineState = seconds, "work"
        else
            proposedPlayback()
        end
    end

    local function settle()
        local count = 0
        while pendingSeconds > 0 and count < 6 do
            local secondsNow = math.min(pendingSeconds, 60)
            calendar:advance(secondsNow, true)
            pendingSeconds = pendingSeconds - secondsNow
            count = count + 1
        end
        if pendingSeconds > 0 then return end
        assert(calendar:settle())
        local settled = calendar:progress()
        assert(settled[1] == active.unlockLevel)
        local rule = work_reward_config.points
        assert(settled[3] - previousPoints == math.floor((seconds / 60) * rule.perBlock / rule.minutes))
        proposedPlayback()
    end

    return function()
        if timelineState == "prepare" then
            prepare()
        elseif timelineState == "work" then
            settle()
        elseif timelineState == "story" then
            for _ = 1, 32 do
                local state = story:state()
                if state == "idle" then
                    assert(progress:canStart(active, calendar:progress()[1], true))
                    emit(true)
                    index, timelineState = index + 1, "prepare"
                    return
                end
                assert(state ~= "choice" and state ~= "loop" and state ~= "script",
                       "A representative route requires formal Player input")
                story:update(.25)
            end
        end
    end
end

local nativeBridgeUpdate
function init() end
function update()
    if not nativeBridgeUpdate then nativeBridgeUpdate = runMainlineBridge(mainlineBridgePlan) end
    nativeBridgeUpdate()
end
function shutdown() end
