local gains, stopped, started = {}, {}, {}
local host = {find = function(_, name)
    return {set = function(_, _, field, value)
                if field == "volume" then gains[name] = value else assert(field == "asset") end
            end,
            try_audio_play = function() started[name] = (started[name] or 0) + 1; return true end,
            audio_stop = function() stopped[name] = true end}
end}
local ambient = new_story_ambient(host, {Rain = "assets:/rain.ogg", Frog = "assets:/frog.ogg"})
local rain = {command = "PlayAmbientBGM", row = 8, arguments = {"Rain", "0"}}
local frog = {command = "PlayAmbientBGM", row = 20, arguments = {"Frog", "0.08"}}
ambient:begin({commands = {rain, {command = "Text"}, frog}})
ambient:effect(rain)
local a, b = "story-ambient-8", "story-ambient-20"
assert(started[a] == 1 and gains[a] == 0)
ambient:update(.75)
assert(math.abs(gains[a] - .25) < 1e-6)
ambient:effect(frog)
ambient:update(1.5)
assert(gains[a] == .5 and gains[b] == .08)
ambient:finish()
assert(stopped[a] and stopped[b])
ambient:begin({commands = {frog}})
assert(started[b] == 2)
