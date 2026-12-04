assert(type(new_story_frame_hold) == "function", "A story command must issue a frame hold")

local active = false
local component = {
    set = function(_, kind, property, value)
        assert(kind == "azure.screen-frame-hold" and property == "active")
        active = value
    end,
}
local host = {find = function(_, name) if name == "opening-story-frame-hold" then return component end end}
local hold = new_story_frame_hold(host)
local function stop(seconds, delay)
    hold:effect({command = "CameraStop_1", holdSeconds = seconds}, delay)
end
hold:begin()
stop(.2, .1)
hold:update(.05)
assert(not active)
hold:update(.05)
assert(active)
hold:update(.19)
assert(active)
hold:update(.01)
assert(not active)
stop(0, 0)
hold:update(.1)
assert(active)
hold:update(.1)
assert(not active)
stop(-1, 0)
hold:update(3)
assert(active)
hold:finish()
assert(not active)
stop(1, 2)
hold:finish()
hold:update(3)
assert(not active)
