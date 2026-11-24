local groups = {}
for i = 1, 31 do groups[i] = "source-id-" .. i end
local played = {"tutorial-fixture"}
for i = 1, 30 do played[#played + 1] = groups[i] end
local saved = {1, played, {}, {}}
local host = {read_save = function(_, slot) assert(slot == "room-unlocks"); return saved end}
assert(completed_room_main_episode(host, groups) == 30)
played[#played + 1] = "unrelated"
played[#played + 1] = groups[31]
assert(completed_room_main_episode(host, groups) == 31)
saved = {1, {groups[31], groups[1], groups[3]}}
assert(completed_room_main_episode(host, groups) == 1)
saved = {2, played}
assert(completed_room_main_episode(host, groups) == 0)
saved = {1, "malformed"}
assert(completed_room_main_episode(host, groups) == 0)
saved = nil
assert(completed_room_main_episode(host, groups) == 0)
