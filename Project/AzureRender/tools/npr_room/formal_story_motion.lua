local function new_joined_story_body(select)
    local legacy = new_story_body(select, story_body_states)
    local useLegacy, active, current, prepared, entrySelected, lastSignal, cameraMotion
    local preparation = {Text = true, ChangeMotion = true, AddTextLoop = true, DirectionGameStartCamera = true}

    local function signal(number)
        if number == -1 then return end
        local motion = assert(joinedStoryMotions[tostring(number)], "Unknown authored story motion")
        if number == current and entrySelected then
            entrySelected = nil
            return
        end
        if number == current and (prepared or not motion.pulse) then return end
        local request = lastSignal == motion.signal and motion.pulse or motion.signal
        select(request)
        current, prepared, entrySelected, lastSignal = number, nil, nil, request
    end

    local body = {}

    function body:begin(chapter)
        useLegacy = joinedBodyChapters[chapter.group] == true
        active, current, prepared, entrySelected, lastSignal, cameraMotion = true, nil, nil, nil, nil, false
        if useLegacy then
            legacy:begin(chapter)
            return
        end
        for _, row in ipairs(chapter.commands) do
            if preparation[row.command] then
                local number = row.bodyMotion or -1
                number = number == -1 and 0 or number
                local motion = assert(joinedStoryMotions[tostring(number)])
                current = number
                if motion.entry then
                    select(motion.entry)
                    entrySelected = true
                else
                    prepared = motion.signal
                end
                return
            end
        end
    end

    function body:update()
        if prepared then
            select(prepared)
            lastSignal, prepared = prepared, nil
        end
    end

    function body:row(row)
        if not active then return end
        local number = row.bodyMotion or -1
        if number == -1 then return end
        if useLegacy and not cameraMotion then
            legacy:row(row)
        else
            signal(number)
            cameraMotion = false
        end
    end

    function body:effect(row)
        if not active then return end
        if row.command == "DirectionGameStartCamera" then
            select(joinedStoryCameraMotion)
            cameraMotion, current, prepared, entrySelected, lastSignal = true, nil, nil, nil, nil
        elseif useLegacy then
            legacy:effect(row)
        end
    end

    function body:finish()
        if useLegacy then legacy:finish() elseif active then select("idle") end
        useLegacy, active, current, prepared, entrySelected, lastSignal, cameraMotion = false, false, nil, nil, nil, nil, false
    end

    return body
end
