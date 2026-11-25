local records = {["work-conversation"] = {1, 1, 2, 0}}
local pressed, blocked = nil, true
local source = {set=function() end, try_audio_play=function() return false end}
local writes = 0
local line = {"assets:/line.ogg", "line", 1, 0, 0}
work_conversations = {{{"assets:/intro.ogg", "intro", 1, 0, 0}, {{"option", line}}}}
self = {
    find=function() return source end,
    ui_visible=function() end, ui_text=function() end,
    pressed=function(_, id) return id == pressed end,
    read_save=function(_, slot) return records[slot] end,
    try_write_save=function(_, slot, value)
        if slot == "room-achievements" then
            if blocked then return false end
            writes = writes + 1
        end
        records[slot] = value
        return true
    end,
}
local function finish(story)
    pressed = "room-choice-option-1"
    story:step(.1, true)
    pressed = nil
    assert(records["work-conversation"][3] == 3)
    story:step(1, true)
    story:step(2, true)
    assert(writes == 0)
    story:step(1, true)
end
finish(new_work_choice())
assert(records["work-conversation"][3] == 0 and records["work-conversation"][5] == true,
       "A completed reply must retain a failed achievement until it is saved")
local restored = new_work_choice()
blocked = false
restored:step(2, true)
assert(writes == 1 and records["room-achievements"][2][1] == "TALK_AFTER_WORK_COUNT")
assert(records["work-conversation"][5] == nil)
records["work-conversation"] = {1, 1, 3, 1}
local repeated = new_work_choice()
for i=1,4 do repeated:step(2, true) end
assert(writes == 1 and records["work-conversation"][3] == 0)

records["work-conversation"] = {1, 1, 2, 0}
local choosing = new_work_choice()
local future = {2, "protected"}
records["work-conversation"] = future
pressed = "room-choice-option-1"
choosing:step(.01, true)
pressed = nil
choosing:flush()
assert(records["work-conversation"] == future)
records["work-conversation"] = {1, 1, 2, 0}
choosing:flush()
local selected = records["work-conversation"]
assert(selected[2] == 1 and selected[3] == 3 and selected[4] == 1)
choosing:flush()
assert(records["work-conversation"] == selected)
