assert(type(new_story_ending) == "function", "The story needs an ending presentation")

local styles, shown, text = {}, {}, {}
local host = {
    ui_class = function(_, id, class, active) styles[id .. ":" .. class] = active end,
    ui_visible = function(_, id, visible) shown[id] = visible end,
    ui_text = function(_, id, value) text[id] = value end,
}
local ending = new_story_ending(host, {cards = {"Project artists", "Community playtesters"},
    fadeIn = .25, hold = .5, fadeOut = .25, gap = .125})
ending:begin()
local wait = ending:effect({command = "BlackFadeOut", row = 4, seconds = .5})
assert(styles["story-ending-veil:story-ending-fade-4"] and not wait())
ending:update(.375)
assert(not wait())
ending:update(.125)
assert(wait())

wait = ending:effect({command = "StartEndCredits"})
assert(shown["story-ending-credits"] and text["story-ending-credit"] == "Project artists" and not wait())
ending:update(1.125)
assert(text["story-ending-credit"] == "Community playtesters" and not wait())
ending:update(1.125)
assert(wait() and not shown["story-ending-credits"])
ending:effect({command = "FinishEndCredits"})
assert(not shown["story-ending-veil"] and not styles["story-ending-veil:story-ending-fade-4"])

local canceled = ending:effect({command = "BlackFadeOut", row = 7, seconds = 1})
ending:effect({command = "StartEndCredits"})
ending:finish()
ending:update(2)
assert(not shown["story-ending-credits"] and not shown["story-ending-veil"] and canceled())
