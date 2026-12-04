local host = {}
local visible, className, loads, stops = false, nil, 0, 0
local audio, position, playing = {}, 0, false
function host:ui_visible(panel, state)
    assert(panel == "story-screen-sharing")
    visible = state
end
function host:ui_class(panel, name, state)
    assert(panel == "story-screen-sharing")
    if state then className = name elseif className == name then className = nil end
end
function host:find(name) assert(name == "story-se-5"); return audio end
function audio:set(component, key, value)
    assert(component == "azure.audio-source")
    self[key] = value
end
function audio:try_audio_play()
    assert(self.asset == "assets:/story-se/test.wav")
    loads, position, playing = loads + 1, 0, true
    return true
end
function audio:audio_position() return position end
function audio:audio_playing() return playing end
function audio:audio_stop() stops, playing = stops + 1, false end

local program = new_story_scene_cues(host)
local start = {command = "ScreenSharing_1_Play"}
local finish = {command = "ScreenSharing_1_End"}
local sound = {command = "PlaySE", row = 5, soundAsset = "story-se/test.wav",
    delaySeconds = .25, stopSeconds = -1, loop = false, frames = 48000, sampleRate = 48000}
program:begin()
program:effect(start, .5)
program:effect(sound, 4)
program:update(.2)
assert(not visible and loads == 0)
program:update(.1)
assert(not visible and loads == 1 and audio.asset ~= "")
program:update(.2)
assert(visible and className == "story-share-enter-1")
position, playing = 1, false
program:update(.1)
assert(stops == 1 and audio.asset == "")
program:effect(finish, .2)
program:update(.1)
assert(className == "story-share-enter-1")
program:update(.1)
assert(visible and className == "story-share-exit")
program:update(7 / 6)
assert(not visible and not className)

program:effect(start, 0)
program:update(.1)
assert(className == "story-share-enter-0")
sound.stopSeconds, sound.loop = .5, true
program:effect(sound, 0)
program:update(.25)
assert(loads == 2 and audio.loop)
program:update(.49)
assert(playing and audio.asset ~= "")
program:update(.01)
assert(stops == 2 and audio.asset == "")
program:effect(sound, 0)
program:update(.25)
assert(loads == 3 and playing)
program:effect(start, 2)
program:effect(sound, 0)
program:finish()
program:update(3)
assert(not visible and not className and loads == 3 and stops == 3 and audio.asset == "")
program:begin()
program:effect(start, .2)
program:effect(finish, .1)
program:update(.3)
assert(visible and className == "story-share-enter-1")
new_story_scene_cues(host, true)
assert(not visible and not className)
