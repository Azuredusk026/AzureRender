local file = assert(io.open("examples/npr-room/assets/music.lua", "r"))
local source = file:read("*a")
file:close()

local program = [[
room_music_autoplay = false
room_music_catalog = {
    {"one", "assets:/one.wav", "First", "Room", 8, false},
    {"gate", "assets:/gate.wav", "Gallery", "Room", 8, true, "gallery"},
    {"last", "assets:/last.wav", "Last", "Room", 8, false},
    {"static", "assets:/static.wav", "Unavailable", "Room", 8, true},
}
room_music_crossfade_sources = {one = "one", gate = "gate", last = "last", static = "static"}
]]
local function audio()
    local source = {asset = "", volume = 0, playing = false, starts = 0, cursor = 0}
    function source:get(_, key) return self[key] end
    function source:set(_, key, value) self[key] = value end
    function source:try_audio_play()
        assert(self.asset ~= "")
        self.playing, self.starts = true, self.starts + 1
        return true
    end
    function source:audio_playing() return self.playing end
    function source:audio_position() return self.cursor end
    function source:audio_pause(paused) self.playing = not paused end
    function source:audio_stop() self.playing = false end
    return source
end

local function room(history)
    local voices, labels, shown = {one = audio(), gate = audio(), last = audio(), static = audio()}, {}, {}
    local host = {history = history}
    local action
    function host:find(name) return voices[name] end
    function host:read_save(slot)
        if slot == "room-unlocks" then return self.history end
        assert(slot == "music")
    end
    function host:try_write_save(name)
        assert(name == "music")
        return true
    end
    function host:pressed(name) return action == name end
    function host:ui_text(name, value) labels[name] = value end
    function host:ui_visible(name, value) shown[name] = value end
    local env = setmetatable({self = host}, {__index = _G})
    assert(load(program .. source, "@test-library", "t", env))()
    env.init()
    local function click(name)
        action = "music-" .. name
        env.update(.017)
        action = nil
    end
    return host, voices, labels, shown, env, click
end

local host, voices, labels, shown, env, click = room({2, {"gallery"}, {}, {}})
click("toggle")
click("list")
assert(labels["music-select-2"] == "Last" and not shown["music-select-3"])
click("select-2")
voices.last.cursor = .5
assert(voices.last.playing and voices.gate.asset == "" and voices.static.asset == "")
host.history = {1, {"gallery", "gallery"}, {}, {}}
env.update(1.1)
assert(labels["music-select-2"] == "Gallery" and labels["music-select-3"] == "Last" and not shown["music-select-4"])
assert(voices.last.cursor == .5 and voices.last.starts == 1 and labels["music-title"] == "Last")
click("select-2")
assert(voices.gate.asset == "assets:/gate.wav" and voices.gate.starts == 1 and voices.last.playing)
local _, _, coldLabels, coldShown, _, coldClick = room(host.history)
coldClick("toggle")
coldClick("list")
assert(coldLabels["music-select-2"] == "Gallery" and coldShown["music-select-3"] and not coldShown["music-select-4"])
print("Music story unlock, stable active source, and cold catalog passed")
