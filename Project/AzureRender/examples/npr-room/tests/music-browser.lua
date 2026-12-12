local pressed, focus, asset
local labels, shown, selected, history = {}, {}, {}, {}
local language = 3
self = {}
function self:read_save(slot)
    if slot == "room-unlocks" then return {1, history} end
    if slot == "room-language" then return {1, language} end
end
function self:try_write_save() return true end
function self:ui_text(key, text) labels[key] = text end
function self:ui_visible(key, visible) shown[key] = visible end
function self:ui_class(key, class, enabled) if class == "selected" then selected[key] = enabled end end
function self:ui_focus(key) focus = key end
function self:pressed(key) return pressed == key end
function self:set(_, key, value) if key == "asset" then asset = value end end
function self:audio_stop() end
function self:try_audio_play() return true end
function self:audio_playing() return true end
function self:audio_position() return 0 end

local function click(key)
    pressed = "music-" .. key
    update(.05)
    pressed = nil
end
init()
click("toggle")
assert(focus == "music-browse-1" and selected[focus])
assert(shown["music-browse-2"] == false and shown["music-browse-3"])
assert(labels["music-browse-3-title"] == "Third" and labels["music-browse-3-artist"] == "C")
click("browse-2")
assert(asset == nil)
click("browse-3")
assert(asset == "three.ogg" and selected["music-browse-3"] and not selected["music-browse-1"])
click("mute")
assert(labels["music-mute"] == "取消静音")
history[1] = "ending"
update(1.1)
assert(shown["music-browse-2"] and labels["music-browse-2-title"] == "Second")
click("browse-2")
assert(asset == "two.ogg" and selected["music-browse-2"])
click("list")
assert(shown["music-list-box"] and not shown["music-browser"])
click("browse-3")
assert(asset == "two.ogg")
click("select-1")
assert(asset == "one.ogg")
click("list")
assert(not shown["music-list-box"] and shown["music-browser"])
click("toggle")
language = 2
click("toggle")
assert(focus == "music-browse-1" and labels["music-mute"] == "Unmute")
