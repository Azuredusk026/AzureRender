local file = assert(io.open("examples/npr-room/assets/music.lua", "r"))
local source = file:read("*a")
file:close()
local config = [[local tracks = {
    {"a", "assets:/a.wav", "First", "Fixture", 2},
    {"b", "assets:/b.wav", "Second", "Fixture", 2},
}
room_music_autoplay = false
room_music_crossfade_sources = {a = "first", b = "second"}
]]

local function audio(asset)
    local voice = {asset = asset, volume = 0, cursor = 0, starts = 0, active = false, available = true}
    function voice:get(_, field) return self[field] end
    function voice:set(_, field, value) self[field] = value end
    function voice:try_audio_play()
        if not self.available then return false end
        self.starts, self.active, self.cursor = self.starts + 1, true, 0
        self.startVolume = self.volume
        return true
    end
    function voice:audio_stop() self.active = false end
    function voice:audio_pause(paused) self.active = not paused end
    function voice:audio_playing() return self.active end
    function voice:audio_position() return self.cursor end
    return voice
end

local a, b = audio("assets:/a.wav"), audio("assets:/b.wav")
local host = audio()
local saved, action
local display = {}
function host:find(name) return ({first = a, second = b})[name] end
function host:read_save() return saved end
function host:try_write_save(_, value) saved = value; return true end
function host:pressed(name) return action == name end
function host:ui_text(id, text) display[id] = text end
function host:ui_visible() end

local env = setmetatable({self = host}, {__index = _G})
assert(load(config .. source, "@production-music", "t", env))()
env.init()
local function click(name)
    action = "music-" .. name
    env.update()
    action = nil
end

click("toggle")
click("play")
assert(a.starts == 1 and a.startVolume == 0 and a.volume == .5, "The bound track must start at zero gain")
b.available = false
click("next")
assert(a.active and a.volume == .5 and b.starts == 0 and display["music-title"] == "First")
assert(display["music-status"] ~= "", "An unavailable destination must show the retry status")
b.available = true
click("next")
assert(a.active and b.active and a.volume == 0 and b.startVolume == 0 and b.volume == .5)
a.cursor, b.cursor = .7, .4
click("next")
assert(a.starts == 1 and b.starts == 1 and a.cursor == .7 and b.cursor == .4)
assert(a.volume == .5 and b.volume == 0, "Reversing must keep both running sources")
click("play")
assert(not a.active and not b.active and saved[2] == false)
click("play")
assert(a.active and b.active and a.starts == 1 and b.starts == 1 and saved[2] == true)
click("quiet")
assert(a.volume == .45 and b.volume == 0 and saved[3] == 45)
print("Bound music panel crossfade, fallback, reversal and pause passed")
