local playlistPlaying, playlistPosition, gain = true, 37, nil
local musicPlaying, currentAsset = false, nil
local offset, looping, trackStarts = 0, true, 0
local transitions = {}
local available = true
local playlist = {
    audio_playing = function() return playlistPlaying end,
    audio_pause = function(_, paused) playlistPlaying = not paused; transitions[#transitions + 1] = paused end,
    audio_position = function() return playlistPosition end,
}
local source = {
    set = function(_, component, property, value)
        assert(component == "azure.audio-source")
        if property == "asset" then currentAsset = value
        elseif property == "volume" then gain = value
        elseif property == "loop" then looping = value
        elseif property == "startOffsetSeconds" then offset = value
        else error(property) end
    end,
    audio_play = function()
        if not available then error("Story music unavailable") end
        assert(currentAsset and gain == 0); musicPlaying = true
    end,
    try_audio_play = function()
        if not available then return false end
        assert(currentAsset and gain == 0)
        musicPlaying, trackStarts = true, trackStarts + 1
        return true
    end,
    audio_stop = function() musicPlaying = false end,
}
local host = {
    find = function(_, id) return ({["room-music"] = playlist, ["opening-story-music"] = source})[id] end,
}
local music = new_story_music(host, {NEWings = "assets:/music/first.ogg", Nostalgia = "assets:/music/tutorial.ogg"})
local function close(a, b) return math.abs(a - b) <= 1e-6 end

music:play({"NEWings", "0.6", "0", "0"})
assert(not playlistPlaying and musicPlaying and currentAsset == "assets:/music/first.ogg")
music:update(.75)
assert(close(gain, .3))
music:update(.75)
assert(close(gain, .6))
music:finish()
music:update(.75)
assert(close(gain, .3) and musicPlaying and not playlistPlaying)
music:update(.75)
assert(gain == 0 and not musicPlaying and playlistPlaying and playlist:audio_position() == 37)
assert(#transitions == 2 and transitions[1] and not transitions[2])

playlistPlaying = false
music:play({"Nostalgia", "0", "0", "0"})
music:update(1.5)
assert(gain == 1 and #transitions == 2 and currentAsset == "assets:/music/tutorial.ogg")
music:finish()
music:update(1.5)
assert(not playlistPlaying and #transitions == 2)

available, playlistPlaying = false, true
music:play({"NEWings", "0.6", "0", "0"})
assert(playlistPlaying and not musicPlaying and playlistPosition == 37,
       "A failed story track must resume the original playlist")
music:finish(); music:update(1.5)
assert(playlistPlaying)
available = true
music:play({"NEWings", "0.6", "0", "0"})
assert(not playlistPlaying and musicPlaying)
music:finish(); music:update(1.5)
assert(playlistPlaying and not musicPlaying and playlistPosition == 37)

music:play({"NEWings", "1", "0", "0"})
music:update(1.5)
assert(type(music.changeVolume) == "function", "Story music needs a gain change during playback")
assert(not music:changeVolume("Nostalgia", .3, 1))
assert(gain == 1)
assert(music:changeVolume("NEWings", 0, 2))
music:update(1)
assert(close(gain, .5))
music:update(1)
assert(gain == 0 and musicPlaying and not playlistPlaying)
assert(music:changeVolume("NEWings", .4, 0))
assert(close(gain, .4))
music:finish()
music:update(1.5)
assert(gain == 0 and not musicPlaying and playlistPlaying)

local outgoingPlaying = true
local outgoing = {
    audio_playing = function() return outgoingPlaying end,
    audio_pause = function(_, paused) outgoingPlaying = not paused end,
}
local inactive = {
    audio_playing = function() return false end,
    audio_pause = function() error("An idle playlist source must stay idle") end,
}
local crossfadeHost = {
    find = function(_, id)
        return ({["room-music-first"] = playlist, ["room-music-second"] = outgoing,
                 ["room-music-idle"] = inactive, ["opening-story-music"] = source})[id]
    end,
}
local fromCrossfade = new_story_music(crossfadeHost, {NEWings = "assets:/music/first.ogg"},
    {"room-music-first", "room-music-second", "room-music-idle"})
assert(fromCrossfade:play({"NEWings", "0.6", "0", "0"}))
assert(not playlistPlaying and not outgoingPlaying)
fromCrossfade:finish()
fromCrossfade:update(1.5)
assert(playlistPlaying and outgoingPlaying and not musicPlaying)

music:begin({musicLoop = false})
assert(music:play({"NEWings", ".6", "123", "25"}))
local initialStarts = trackStarts
assert(not looping and offset == 123)
music:update(12.5)
assert(close(gain, .3))
assert(music:play({"NEWings", ".6", "0", "5"}))
music:update(.75)
assert(close(gain, .15) and trackStarts == initialStarts and offset == 123)
music:update(1.25)
assert(trackStarts == initialStarts + 1 and offset == 0 and not looping)
assert(close(gain, .06))
music:update(4.5)
assert(close(gain, .6))
music:finish()
music:update(1.5)
assert(playlistPlaying and not musicPlaying)
