function new_story_scene_cues(host, hasPanel)
    local cues = {}
    local panel = "story-screen-sharing"
    local audio = "azure.audio-source"
    local scheduled, sounds = {}, {}
    local elapsed, phase, exitAt, sequence = 0, nil, nil, 0
    if hasPanel then
        for _, name in ipairs({"story-share-enter-0", "story-share-enter-1", "story-share-exit"}) do
            host:ui_class(panel, name, false)
        end
        host:ui_visible(panel, false)
    end

    local function clearPanel()
        if not phase then return end
        host:ui_class(panel, phase, false)
        host:ui_visible(panel, false)
        phase, exitAt = nil, nil
    end

    local function showPanel(enter)
        if enter then
            sequence = 1 - sequence
            host:ui_visible(panel, true)
        elseif not phase or exitAt then
            return
        end
        if phase then host:ui_class(panel, phase, false) end
        phase = enter and ("story-share-enter-" .. sequence) or "story-share-exit"
        exitAt = not enter and (elapsed + 7 / 6) or nil
        host:ui_class(panel, phase, true)
    end

    local function stopSound(id)
        local active = sounds[id]
        if not active then return end
        active.source:audio_stop()
        active.source:set(audio, "asset", "")
        sounds[id] = nil
    end

    local function startSound(row)
        local id = row.row
        stopSound(id)
        local source = assert(host:find("story-se-" .. id), "Missing story sound source")
        source:set(audio, "loop", row.loop)
        source:set(audio, "asset", "assets:/" .. row.soundAsset)
        if source:try_audio_play() then
            sounds[id] = {source = source, loop = row.loop, duration = row.frames / row.sampleRate,
                          stopAt = row.stopSeconds >= 0 and (elapsed + row.stopSeconds) or nil}
        else
            source:set(audio, "asset", "")
        end
    end

    local function schedule(command, seconds, row)
        local entry = {command = command, due = elapsed + seconds, row = row}
        local index = #scheduled + 1
        while index > 1 and entry.due < scheduled[index - 1].due do index = index - 1 end
        table.insert(scheduled, index, entry)
    end

    function cues:effect(row, delay)
        local command = row.command
        if command == "ScreenSharing_1_Play" or command == "ScreenSharing_1_End" then
            schedule(command, delay)
        elseif command == "PlaySE" then
            schedule(command, row.delaySeconds, row)
        end
    end

    function cues:finish()
        scheduled = {}
        for id in pairs(sounds) do stopSound(id) end
        clearPanel()
        elapsed, sequence = 0, 0
    end

    function cues:begin()
        self:finish()
    end

    function cues:update(dt)
        elapsed = elapsed + dt
        if exitAt and elapsed + 1e-7 >= exitAt then clearPanel() end
        for id, active in pairs(sounds) do
            if (active.stopAt and elapsed + 1e-7 >= active.stopAt)
                or (not active.loop and not active.source:audio_playing()
                    and active.source:audio_position() >= active.duration) then
                stopSound(id)
            end
        end
        while scheduled[1] and elapsed + 1e-7 >= scheduled[1].due do
            local entry = table.remove(scheduled, 1)
            if entry.command == "PlaySE" then
                startSound(entry.row)
            else
                showPanel(entry.command == "ScreenSharing_1_Play")
            end
        end
    end

    return cues
end
