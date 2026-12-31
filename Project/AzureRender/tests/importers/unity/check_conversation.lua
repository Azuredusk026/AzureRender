dofile("assets_public/importers/unity/runtime/runtime_progress.lua")
dofile("assets_public/importers/unity/runtime/runtime_conversation.lua")
local saved,failed={},false
local p={story=function(k)return saved[k] end, seen=function(k)return saved["seen/"..k] end}
function p.saveStory(fields)
    if failed then return false end
    for k,v in pairs(fields) do saved[k]=v end
    return true
end
local hours,replies={},{}
for i=1,24 do hours[i],replies[i]=i<=11 and "early" or "late","evening" end
local spec={interval=120,idle={lo=3,hi=12,reset=8,chance=70,limit=2},
    welcome={chance=35,first="first",same="same",milestone=100,reward="rare",hours=hours,
        windows={{days=2,type="usual"},{days=14,type="fortnight"}},otherwise="away",
        pools={first={1},same={2,3},usual={4},early={5},late={6},rare={7},fortnight={8},away={9}}},
    reactions={tapWork={default="work",hours=replies,chance=50},idle={default="rest",hours=replies,chance=50}},
    pools={work={10},evening={11,12},rest={13},short={14},long={15}},
    specials={{hour=7,untilMinute=29,chance=20,pool={16}},{min=7200,max=10000,chance=20,pool={17,18}}},
    exit={{min=3600,chance=60,type="long"},{max=30,chance=90,type="short"}}}
local value=.01
local function open() return Conversation.open(spec,p,function() return value end) end
local scheduler=open()
local function welcome(stamp,tutorial)
    local index,touch=scheduler.welcome(stamp,tutorial)
    return index,touch
end
local index,touch=welcome("20240228235959",true)
assert(index==1 and touch and saved["login/count"]==1)
scheduler=open()
assert(welcome("20240229000001",false)==5)
local normal,near=welcome("20240229020000",false)
assert(not near and (normal==2 or normal==3))
scheduler=open()
assert(welcome("20240229020002",false)~=normal)
assert(welcome("20240303120000",false)==8)
assert(welcome("20240305140000",false)==6)
value=.95
assert(welcome("20240307190000",false)==4)
assert(welcome("20240406100000",false)==9)
saved["login/count"]=99
assert(welcome("20240407120000",false)==7)
failed=true
local before=saved["login/stamp"]
assert(welcome("20240507120000",false)==9 and saved["login/stamp"]==before)
failed=false
-- Same-day repeats exhaust the relevant pools before reuse.
assert(scheduler.reaction("tapWork","20240407095500")==10)
value=0
assert(scheduler.reaction("tapWork","20240407095500")==11)
assert(scheduler.reaction("tapWork","20240407095500")==12)
assert(scheduler.reaction("exit","20240407120000")==14)
assert(scheduler.reaction("idle","20240407072900")==16)
assert(scheduler.reaction("idle","20240407072959")~=16)
assert(scheduler.reaction("idle","20240408073000")~=16)
assert(scheduler.reaction("idle","20240408070100")==16)
local count=0
local function fire() count=count+1 return true end
scheduler.step(7200,"work",true,fire)
assert(count==0 and scheduler.reaction("exit","20240407143000")==15)
assert(scheduler.reaction("idle","20240407150000")==17)
local nextId=scheduler.reaction("idle","20240407150001")
assert(nextId~=17 and nextId~=18)
scheduler.step(2,"rest",true,fire)
scheduler.step(5,"rest",true,fire)
assert(count==0)
scheduler.step(1,"rest",true,fire)
scheduler.step(3,"rest",false,fire)
assert(count==1)
scheduler.restart()
scheduler.step(2,"rest",true,fire)
assert(count==1)
scheduler.step(2,"rest",true,fire)
scheduler.step(60,"rest",true,fire)
assert(count==2)
scheduler.step(1,"work",true,fire)
scheduler.step(12,"rest",true,function()return false end)
scheduler.step(1,"rest",true,fire)
assert(count==3)
local items={{id="read",args={"20","80"}},{id="new",args={"60","1"}},
             {id="locked",args={"100","100"}},{id="zero",args={"0","0"}}}
saved["seen/read"]=true
local function allowed(book) return book.id~="locked" end
value=.5
assert(scheduler.interlude(items,allowed)==items[2])
assert(scheduler.interlude(items,allowed)==items[2]) -- Admit only after playback starts.
scheduler.started(items[2])
assert(not scheduler.interlude(items,allowed))
scheduler.step(120,"rest",false,fire)
assert(scheduler.interlude(items,allowed)==items[1])
value=0
assert(not scheduler.interlude({items[3],items[4]},allowed))

-- Work duration scales choice probability. The first accepted chat consumes the break.
spec.choice={ramp=300,seconds=1200,maximum=.25}
value=.13
local choice=open()
choice.offer(150)
assert(not choice.reflect())
value=.12
assert(choice.reflect())
choice.accept()
assert(not choice.reflect())
choice.offer(6000)
value=.26
assert(not choice.reflect())
value=.10
assert(choice.reflect())
choice.step(1200,"rest",false,fire)
assert(not choice.reflect())
choice.offer(600)
choice.offer(0)
assert(not choice.reflect())
