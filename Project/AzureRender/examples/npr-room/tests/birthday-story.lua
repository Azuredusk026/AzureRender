local date, birthday, progress = "20261125043000", {1, 11, 25}, {1, {"tutorial_01"}, {}, {}}
local host = {
    local_datetime = function() return date end,
    read_save = function(_, slot) if slot == "room-unlocks" then return progress end; return birthday end,
}
local main = {}
for i = 1, 32 do main[i] = string.format("main_%02d", i) end
local function eligible() return room_birthday_today(host, main) end
assert(eligible())
birthday = {2, 11, 25}
assert(not eligible())
birthday = {1, 2, 29}
date = "21000301000000"
assert(eligible())
date = "20000301000000"
assert(not eligible())
date = "20000229000000"
assert(eligible())
birthday = {1, 4, 1}
date = "20260401000000"
assert(eligible())
for i = 1, 3 do table.insert(progress[2], main[i]) end
assert(not eligible())
birthday, date = {1, 11, 25}, "20261125000000"
for i = 4, 31 do table.insert(progress[2], main[i]) end
assert(not eligible())
table.insert(progress[2], main[32])
assert(eligible())
progress[2] = {main[1]}
assert(not eligible())
progress = {2, {"tutorial_01"}}
assert(not eligible())
