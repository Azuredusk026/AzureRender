function new_story_music(host, tracks, playlistSources)
    local playlist = {}
    for i, name in ipairs(playlistSources or {"room-music"}) do playlist[i] = assert(host:find(name)) end
    local source = assert(host:find("opening-story-music"))
    local music = {}
    local gain, fade, activeTrack, queued = 0, nil, nil, nil
    local loop = true
    local suspended = {}

    local function pausePlaylist()
        for _, voice in ipairs(playlist) do
            if voice:audio_playing() then
                voice:audio_pause(true)
                suspended[#suspended + 1] = voice
            end
        end
    end

    local function resumePlaylist()
        for _, voice in ipairs(suspended) do voice:audio_pause(false) end
        suspended = {}
    end

    local function volume(value)
        gain = value
        source:set("azure.audio-source", "volume", value)
    end

    local function transition(to, seconds, action)
        if seconds == 0 then
            fade = nil
            volume(to)
        else
            fade = {from = gain, to = to, duration = seconds, elapsed = 0, action = action}
        end
    end

    local function start(request)
        source:set("azure.audio-source", "asset", request.asset)
        source:set("azure.audio-source", "loop", request.loop)
        source:set("azure.audio-source", "startOffsetSeconds", request.offset)
        volume(0)
        if not source:try_audio_play() then
            resumePlaylist()
            activeTrack, fade = nil, nil
            return false
        end
        activeTrack = request.track
        transition(request.gain, request.duration)
        return true
    end

    function music:begin(chapter)
        loop = chapter.musicLoop ~= false
    end

    function music:play(arguments)
        local track = arguments[1]
        local asset = assert(tracks[track])
        local ratio, offset, seconds = tonumber(arguments[2]), tonumber(arguments[3]), tonumber(arguments[4])
        assert(ratio and offset >= 0 and seconds >= 0)
        local request = {track = track, asset = asset, offset = offset, loop = loop,
            gain = ratio == 0 and 1 or math.max(0, math.min(1, ratio)),
            duration = seconds == 0 and 1.5 or seconds}
        if activeTrack then
            queued = request
            if not fade or fade.action ~= "replace" then transition(0, 1.5, "replace") end
            return true
        end
        pausePlaylist()
        return start(request)
    end

    function music:changeVolume(track, target, seconds)
        if track ~= activeTrack or queued then return false end
        transition(target, seconds)
        return true
    end

    function music:finish()
        queued = nil
        if activeTrack then transition(0, 1.5, "stop") end
    end

    function music:update(dt)
        while fade do
            local step = math.min(dt, fade.duration - fade.elapsed)
            fade.elapsed = fade.elapsed + step
            local progress = fade.elapsed / fade.duration
            volume(fade.from + (fade.to - fade.from) * progress)
            if progress < 1 then return end
            local action = fade.action
            fade = nil
            if action then
                source:audio_stop()
                activeTrack = nil
                local request = queued
                queued = nil
                if request then start(request) else resumePlaylist() end
            end
            dt = dt - step
            if dt <= 0 then return end
        end
    end

    return music
end
