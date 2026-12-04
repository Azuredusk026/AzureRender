local names = {
    ["opening-story-glitch"] = "azure.screen-glitch",
    ["opening-story-screen-move"] = "azure.screen-move",
    ["opening-story-blackout"] = "azure.screen-blackout",
    ["opening-story-noise"] = "azure.screen-noise",
    ["opening-story-chromatic"] = "azure.screen-chromatic",
}
local sources, values = {}, {}
for node, expected in pairs(names) do
    values[node] = 0
    sources[node] = {set = function(_, component, key, value)
        assert(component == expected and key == "unstable")
        values[node] = value
    end}
end
local host = {find = function(_, node) return sources[node] end}
local effects = new_story_unstable(host)
local function ratio(amount, seconds, ease)
    return {command = "DirectionAdjustAllUnstable", arguments = {amount, seconds, ease}, row = 1}
end
local function check(value)
    for _, actual in pairs(values) do assert(math.abs(actual - value) < 1e-6, actual) end
end
effects:begin({category = 1, commands = {ratio(".8", "2", "isSine")}}, false)
check(0)
effects:effect(ratio(".8", "2", "isSine"), .5)
effects:update(.25)
check(0)
effects:update(.75)
check(.2)
effects:update(.5)
check(.4)
effects:effect(ratio(".2", "0", "0"), .25)
effects:update(.25)
check(.2)
effects:effect(ratio("1", "0", "0"), 1)
effects:finish()
effects:update(2)
check(0)
effects:begin({category = 1, commands = {}}, true)
effects:effect(ratio("1", "0", "0"), 0)
effects:update(.01)
check(1)
effects:finish()
check(0)
effects:effect(ratio("1", "2", "0"), 0)
effects:update(.5)
check(.4375)
effects:finish()
check(0)
