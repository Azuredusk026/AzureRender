function new_story_ambient(host, assets)
    local ambient = {}
    local active, prepared = {}, {}
    local motion = {Text = true, AddTextLoop = true, ChangeMotion = true, DirectionGameStartCamera = true}

    local function start(row)
        local source = assert(host:find("story-ambient-" .. row.row))
        local volume = assert(tonumber(row.arguments[2]))
        if volume == 0 then volume = .5 end
        source:set("azure.audio-source", "asset", assert(assets[row.arguments[1]]))
        source:set("azure.audio-source", "volume", 0)
        if source:try_audio_play() then
            active[row.row] = {source = source, volume = math.min(1, math.max(0, volume)), elapsed = 0}
        end
    end

    function ambient:begin(chapter)
        prepared = {}
        for _, row in ipairs(chapter.commands) do
            if motion[row.command] then break end
            if row.command == "PlayAmbientBGM" then
                start(row)
                prepared[row.row] = true
            end
        end
    end

    function ambient:effect(row)
        if row.command ~= "PlayAmbientBGM" then return end
        if prepared[row.row] then prepared[row.row] = nil else start(row) end
    end

    function ambient:update(dt)
        for _, sound in pairs(active) do
            if sound.elapsed < 1.5 then
                sound.elapsed = math.min(1.5, sound.elapsed + dt)
                sound.source:set("azure.audio-source", "volume", sound.volume * (sound.elapsed / 1.5))
            end
        end
    end

    function ambient:finish()
        for _, sound in pairs(active) do sound.source:audio_stop() end
        active, prepared = {}, {}
    end

    return ambient
end
