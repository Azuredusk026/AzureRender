function new_story_music(host, tracks, playlistSources)
    local playlist = {}
    for i, name in ipairs(playlistSources or {"room-music"}) do playlist[i] = assert(host:find(name)) end
    local source = assert(host:find("opening-story-music"))
    local music = {}
    local gain, fade, activeTrack = 0, nil, nil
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

    local function transition(to, seconds, stop)
        if seconds == 0 then
            fade = nil
            volume(to)
        else
            fade = {from = gain, to = to, duration = seconds, elapsed = 0, stop = stop}
        end
    end

    function music:play(arguments)
        local asset = assert(tracks[arguments[1]])
        local ratio, offset, seconds = tonumber(arguments[2]), tonumber(arguments[3]), tonumber(arguments[4])
        assert(offset == 0 and seconds >= 0)
        if activeTrack then
            source:audio_stop()
        else
            pausePlaylist()
        end
        activeTrack = arguments[1]
        source:set("azure.audio-source", "asset", asset)
        volume(0)
        if not source:try_audio_play() then
            resumePlaylist()
            activeTrack, fade = nil, nil
            return false
        end
        transition(ratio == 0 and 1 or math.max(0, math.min(1, ratio)), seconds == 0 and 1.5 or seconds)
        return true
    end

    function music:changeVolume(track, target, seconds)
        if track ~= activeTrack then return false end
        transition(target, seconds)
        return true
    end

    function music:finish()
        if activeTrack then transition(0, 1.5, true) end
    end

    function music:update(dt)
        if not fade then return end
        fade.elapsed = math.min(fade.duration, fade.elapsed + dt)
        local progress = fade.elapsed / fade.duration
        volume(fade.from + (fade.to - fade.from) * progress)
        if progress < 1 then return end
        local finished = fade.stop
        fade = nil
        if finished then
            source:audio_stop()
            resumePlaylist()
            activeTrack = nil
        end
    end

    return music
end
