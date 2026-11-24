local source = {
    {group="smalltalk_01", unlock="main_01", timing="Break", content="None", unseen=25, seen=5},
    {group="smalltalk_02", unlock="main_16", timing="Break", content="None", unseen=35, seen=6},
    {group="smalltalk_03", unlock="main_09", timing="GameStartAndBreak", content="SmallTalk_CatHeadphone", unseen=50, seen=4},
}
local prefix, score = "20261231235900", .25
local host = {local_datetime=function() return prefix end}
local selector = new_break_smalltalk_selector(host, source, 600, function(n) return n and 1 or score end)
assert(selector:choose({}, false) == nil)
assert(selector:choose({main_01=true}, false) == "smalltalk_01")
score = .251
assert(selector:choose({main_01=true}, false) == nil)
score = .05
assert(selector:choose({main_01=true, smalltalk_01=true, main_16=true}, false) == "smalltalk_02")
assert(selector:choose({main_01=true, smalltalk_01=true}, false) == "smalltalk_01")
selector:started()
prefix = "20270101000859"
assert(selector:choose({main_01=true}, false) == nil)
prefix = "20270101000900"
selector:finished("smalltalk_01")
assert(selector:choose({main_01=true, main_16=true}, false) == "smalltalk_02")
assert(selector:choose({main_01=true}, false) == nil)
score = 0
assert(selector:choose({main_09=true}, true) == nil)
assert(selector:choose({main_09=true, smalltalk_03=true}, false) == nil)
assert(selector:choose({main_09=true, smalltalk_03=true}, true) == "smalltalk_03")
