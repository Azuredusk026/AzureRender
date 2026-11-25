function new_work_choice(random, translate)
    random = random or math.random
    translate = translate or function(text) return text end
    local timer = self
    local voice = assert(timer:find("room-choice-voice"))
    local slot = "work-conversation"
    local intro, options, response = 1, 2, 3
    local worked, available, probability = 0, 0, 0
    local episode, stage, selected = 0, 0, 0
    local lineup, last = {}, nil
    local line, delay, hold, fallback
    local controller = {}
    local achievements = new_room_achievements and new_room_achievements(timer)
    local pendingAchievement, achievementRetry = false, 0
    local pendingCheckpoint, checkpointRetry

    local function writeCheckpoint(value)
        local saved = timer:read_save(slot)
        local future = type(saved) == "table" and type(saved[1]) == "number" and saved[1] > 1
        local ok = not future and timer:try_write_save(slot, value)
        pendingCheckpoint = not ok and value or nil
        checkpointRetry = 1
        timer:ui_text("room-choice-status", ok and "" or "Conversation progress could not be saved")
    end

    local function checkpoint()
        local value = {1, episode, stage, selected}
        if pendingAchievement then value[5] = true end
        writeCheckpoint(value)
    end

    local function playLine(value)
        line, delay, hold, fallback = value, value[4], nil, nil
        timer:ui_visible("room-choice-options", false)
        timer:ui_visible("room-choice-caption", false)
    end

    local function showOptions()
        local story = work_conversations[episode]
        timer:ui_text("room-choice-question", translate(story[1][2]))
        for index, option in ipairs(story[2]) do timer:ui_text("room-choice-option-" .. index, translate(option[1])) end
        timer:ui_visible("room-choice-caption", false)
        timer:ui_visible("room-choice-options", true)
    end

    local function nextEpisode()
        if #lineup == 0 then
            for index = 1, #work_conversations do lineup[index] = index end
            for index = #lineup, 2, -1 do
                local other = random(index)
                lineup[index], lineup[other] = lineup[other], lineup[index]
            end
            if #lineup > 1 and lineup[#lineup] == last then
                lineup[1], lineup[#lineup] = lineup[#lineup], lineup[1]
            end
        end
        last = table.remove(lineup)
        return last
    end

    local saved = timer:read_save(slot)
    pendingAchievement = type(saved) == "table" and saved[1] == 1 and saved[5] == true
    if type(saved) == "table" and saved[1] == 1 and work_conversations[saved[2]] then
        local savedStage, savedOption = saved[3], saved[4]
        local story = work_conversations[saved[2]]
        if savedStage == options or savedStage == intro or (savedStage == response and story[2][savedOption]) then
            episode, stage = saved[2], savedStage
            if stage == options then showOptions()
            elseif stage == intro then playLine(story[1])
            else selected = savedOption; playLine(story[2][selected][2]) end
        end
    end

    function controller:flush()
        if pendingCheckpoint then writeCheckpoint(pendingCheckpoint) end
    end

    function controller:recordWork(seconds) worked = worked + seconds end

    function controller:enable()
        probability = math.min(1, worked / work_choice_parameters.fullProbabilitySeconds)
            * work_choice_parameters.probability
        available = work_choice_parameters.availableSeconds
    end

    function controller:resetWindow()
        available, probability = 0, 0
    end

    function controller:complete()
        self:enable()
        worked = 0
    end

    function controller:step(dt, mayStart, languageChanged)
        if pendingCheckpoint then
            checkpointRetry = checkpointRetry - dt
            if checkpointRetry <= 0 then writeCheckpoint(pendingCheckpoint) end
        end
        if pendingAchievement and achievements then
            achievementRetry = achievementRetry - dt
            if achievementRetry <= 0 then
                achievementRetry = 1
                if achievements:once("TALK_AFTER_WORK_COUNT") then
                    pendingAchievement = false
                    checkpoint()
                end
            end
        end
        available = math.max(0, available - dt)
        if episode == 0 then
            if not mayStart or not timer:pressed("room-voice-talk") or available <= 0 or probability <= 0
                or random() > probability then return false end
            available, episode, stage = 0, nextEpisode(), intro
            checkpoint()
            playLine(work_conversations[episode][1])
        end

        if stage == options then
            if languageChanged then showOptions() end
            for index, option in ipairs(work_conversations[episode][2]) do
                if timer:pressed("room-choice-option-" .. index) then
                    stage, selected = response, index
                    checkpoint()
                    playLine(option[2])
                    break
                end
            end
        elseif delay then
            delay = delay - dt
            if delay <= 0 then
                delay = nil
                voice:set("azure.audio-source", "asset", line[1])
                if not voice:try_audio_play() then fallback = line[3] end
                timer:ui_text("room-choice-line", translate(line[2]))
                timer:ui_visible("room-choice-caption", true)
            end
        elseif hold then
            hold = hold - dt
            if hold <= 0 then
                if stage == intro then
                    stage = options
                    checkpoint()
                    showOptions()
                else
                    if achievements then
                        pendingAchievement = not achievements:once("TALK_AFTER_WORK_COUNT")
                        achievementRetry = 1
                    end
                    episode, stage, selected = 0, 0, 0
                    checkpoint()
                    timer:ui_visible("room-choice-caption", false)
                end
            end
        elseif fallback then
            fallback = math.max(0, fallback - dt)
            if fallback == 0 then fallback, hold = nil, line[5] end
        elseif not voice:audio_playing() and voice:audio_position() >= line[3] then
            hold = line[5]
        end
        if languageChanged and stage ~= options and episode ~= 0 and not delay then
            timer:ui_text("room-choice-line", translate(line[2]))
        end
        return true
    end

    return controller
end
