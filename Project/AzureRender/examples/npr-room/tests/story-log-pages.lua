local chapters, played, visible = {}, {}, {}
for i = 1, 16 do
    local group = "fixture-" .. i
    chapters[i] = {group = group, category = 1, unlockLevel = i, title = {En = group}}
    if i ~= 2 and i ~= 5 and i ~= 9 then played[#played + 1] = group end
end
local action
local host = {
    read_save = function() return {1, played, {}, {}} end,
    pressed = function(_, id) return id == action end,
    ui_text = function() end,
    ui_visible = function(_, id, value) visible[id] = value end,
}
local player = new_story_player(host, chapters, {}, function() return "En" end,
    function() return 1 end, {update = function() end}, {})
local function click(id)
    action = "opening-story-" .. id
    player:update(0, true, false)
end
local function check(previous, nextPage, indices)
    local expected = {}
    for _, i in ipairs(indices) do expected[i] = true end
    for i in ipairs(chapters) do
        assert(visible["opening-story-replay-" .. i] == (expected[i] == true))
    end
    assert(visible["opening-story-log-previous"] == previous)
    assert(visible["opening-story-log-next"] == nextPage)
end
click("log")
check(false, true, {1, 3, 4, 6, 7, 8})
click("log-next")
check(true, true, {10, 11, 12, 13, 14, 15})
click("log-next")
check(true, false, {16})
click("log-previous")
check(true, true, {10, 11, 12, 13, 14, 15})
