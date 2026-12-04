function new_room_story(driver, progress)
    local story = {}
    local phase = "idle"
    local chapter, replay, position, row, auto, remaining, choice, used, ready
    local loopLines, loop
    local effectDelay = 0
    local choices = {Selection = true, TutorialSelection = true}
    local delayed = {DirectionMonochromeNoise = true, DirectionChromaticAberration = true,
                     DirectionGlitch1 = true, DirectionScreenMove = true, DirectionBlackOut = true,
                     DirectionGameStartCamera = true, CameraStop_1 = true,
                     ScreenSharing_1_Play = true, ScreenSharing_1_End = true, DirectionAdjustAllUnstable = true}

    local function seek(index)
        position, phase = index, "read"
    end

    local function motionTiming(index)
        local value = row.arguments and row.arguments[index]
        local seconds = (value == nil or value == "") and 0 or tonumber(value)
        assert(type(seconds) == "number" and seconds < math.huge
               and (seconds >= 0 or (index == 2 and seconds == -1)), "Invalid story motion timing")
        return seconds
    end

    local function changeMotion()
        local hold = motionTiming(2)
        local completed = driver:motion(row)
        if hold == -1 then
            ready = type(completed) == "function" and completed or nil
            remaining, phase = 30, "motion-end"
        elseif hold > 0 then
            remaining, phase = hold, "wait"
        else
            seek(position + 1)
        end
    end

    local function finish(completed)
        if completed and not replay and not progress:complete(chapter) then
            phase = "persist"
            return
        end
        driver:finish(chapter, replay, completed)
        phase, chapter = "idle", nil
    end

    local function branch(target)
        if type(target) ~= "number" or target < 1 or target % 1 ~= 0
            or type(chapter.commands[target]) ~= "table" then
            finish(false)
            return
        end
        driver:clear()
        seek(target)
    end

    local function displayChoices(command)
        choice = {}
        local index = position
        while chapter.commands[index] and chapter.commands[index].command == command do
            choice[#choice + 1] = chapter.commands[index]
            index = index + 1
        end
        driver:clear()
        driver:choices(choice, used)
        phase = "choice"
    end

    local function nextLoopLine()
        if #loop.bag == 0 then
            for i = 1, #loopLines do
                local j = math.random(i)
                loop.bag[i] = loop.bag[j]
                loop.bag[j] = i
            end
            local count = #loop.bag
            if count > 1 and loop.bag[count] == loop.last then
                loop.bag[count], loop.bag[1] = loop.bag[1], loop.bag[count]
            end
        end
        loop.last = table.remove(loop.bag)
        driver:motion(loopLines[loop.last])
        loop.time, loop.stage = row.minDelay, "before"
    end

    local function updateLoop(dt, input)
        if loop.menu then
            if type(input) == "number" and loop.menu[input] then loop.selected = loop.menu[input] end
        elseif loop.menuDelay then
            loop.menuDelay = loop.menuDelay - dt
            if loop.menuDelay <= 0 then
                loop.menu = {}
                local index = row.optionStart
                while chapter.commands[index] and chapter.commands[index].command == "Selection" do
                    loop.menu[#loop.menu + 1] = chapter.commands[index]
                    index = index + 1
                end
                driver:choices(loop.menu, used)
            end
        end
        if loop.stage == "speaking" then
            if not driver:textReady() then return end
            if not loop.menuDelay then loop.menuDelay = row.choiceDelay end
            loop.stage = "interval"
            loop.time = row.minDelay + math.random() * (row.maxDelay - row.minDelay)
        else
            loop.time = loop.time - dt
            if loop.time > 1e-7 then return end
            if loop.stage == "before" then
                driver:text(loopLines[loop.last])
                loop.stage = "speaking"
                return
            end
            if not loop.selected then nextLoopLine(); return end
        end
        if loop.selected then
            local target = loop.selected.target
            loop = nil
            branch(target)
        end
    end

    local function step()
        row = chapter.commands[position]
        if not row or row.command == "EndScenario" then finish(true); return end
        local command = row.command
        if command == "Text" then
            driver:motion(row)
            remaining, phase = row.delay, "delay"
        elseif command == "AddTextLoop" then
            loopLines[#loopLines + 1] = row
            seek(position + 1)
        elseif command == "StartTextLoop" then
            loop, phase = {bag = {}}, "loop"
            nextLoopLine()
        elseif command == "WaitForSeconds" then
            remaining, phase = row.seconds, "wait"
        elseif command == "ChangeMotion" then
            local delay = motionTiming(1)
            if delay > 0 then remaining, phase = delay, "motion-lead" else changeMotion() end
        elseif command == "ReadNextForScript" then
            driver:clear()
            phase = "script"
        elseif choices[command] then
            displayChoices(command)
        elseif command == "Jump" then
            branch(row.target)
        else
            if command == "SetDirectionDelaySeconds" then
                effectDelay = assert(tonumber(row.arguments[1]))
            elseif command == "StartSelectOnce" then
                used = {}
            elseif command == "DeactivateNormalText" then
                driver:clear()
            elseif command ~= "TalkLogOnlyPlayBGM" or replay then
                ready = driver:effect(row, delayed[command] and effectDelay or 0)
                if delayed[command] then effectDelay = 0 end
            end
            if ready then phase = "effect" else seek(position + 1) end
        end
    end

    function story:state() return phase end

    function story:start(selected, level, log, automatic)
        if phase ~= "idle" or not progress:canStart(selected, level, log) then return false end
        chapter, replay, auto, used, ready, effectDelay = selected, log, automatic == true, {}, nil, 0
        loopLines, loop = {}, nil
        seek(1)
        driver:begin(chapter, replay)
        return true
    end

    function story:cancel()
        if chapter and phase ~= "persist" then finish(false) end
    end

    function story:update(dt, input)
        if not chapter then return end
        if input == "skip" then finish(true); return end
        if input == "auto" then auto = not auto end
        if phase == "persist" and input == "next" then finish(true); return end
        if phase == "script" and input == "script" then seek(position + 1) end
        if phase == "loop" then
            updateLoop(dt, input)
        elseif phase == "choice" and type(input) == "number" then
            local selected = choice[input]
            if selected then
                if selected.usedKey then used[selected.usedKey] = true end
                branch(selected.target)
            end
        elseif phase == "effect" and ready() then
            ready = nil
            seek(position + 1)
        elseif phase == "motion-end" then
            remaining = remaining - dt
            if (ready and ready()) or remaining <= 1e-7 then
                ready = nil
                seek(position + 1)
            end
        elseif phase == "text" then
            if driver:textReady() then
                local nextRow = chapter.commands[position + 1]
                if input == "next" or (nextRow and nextRow.command == "Selection") then
                    seek(position + 1)
                else
                    remaining = math.max(0, remaining - dt)
                    if auto and remaining <= 1e-7 then seek(position + 1) end
                end
            elseif input == "next" then
                driver:reveal()
            end
        end
        if phase == "motion-lead" then
            remaining = remaining - dt
            if remaining > 1e-7 then return end
            changeMotion()
            if phase ~= "read" then return end
        end
        if phase == "delay" or phase == "wait" then
            remaining = remaining - dt
            if remaining > 1e-7 then return end
            if phase == "delay" then
                driver:text(row)
                remaining, phase = row.hold, "text"
                return
            end
            seek(position + 1)
        end
        if phase ~= "read" then return end
        local budget = #chapter.commands + 1
        while phase == "read" and budget > 0 do
            budget = budget - 1
            step()
            if phase == "delay" and remaining == 0 then
                driver:text(row)
                remaining, phase = row.hold, "text"
            end
        end
        assert(phase ~= "read", "Story command loop requires a wait or input")
    end

    return story
end
