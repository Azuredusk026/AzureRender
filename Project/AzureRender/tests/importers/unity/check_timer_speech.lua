-- Deterministic boundary conditions and exclusion across interval and count-up.
dofile("assets_public/importers/unity/runtime/runtime_conversation.lua")
local function rule(index,key,limit,probability)
    return {when=key,seconds=limit,chance=probability,interval={index},elapsed={index+1}}
end
local base={interval={15,16,17},elapsed={18,19}}
local timeplan={finishOnLastWork=true,
    begin={{interval={1},when="plannedMin",seconds=120,chance=50},rule(2,"gapMax",20,50),base},
    rest={rule(4,"spanMax",10,50),rule(6,"spanMin",60,50),base},
    finish={rule(8,"totalMin",120,50),rule(10,"totalMax",8,50),{interval={12},when="midway",chance=50},base}}
local books={}
for i=1,19 do books[i]={rows={{text=tostring(i>=18 and i-3 or i)}}} end
local roll=.49
local choose=Conversation.timer(timeplan,books,function()return roll end)
local stats={planned=120,cycle=1,gap=20,span=10,total=120,midway=true}
local function selected(phase,mode)return choose(phase,mode or "interval",stats) end
assert(selected("begin")==1 and selected("begin","elapsed")==3)
stats.planned=119
assert(selected("begin")==2)
stats.cycle=2
assert(selected("begin")>=15)
stats.cycle,stats.gap=1,21
assert(selected("begin")>=15)
assert(selected("rest")==4 and selected("rest","elapsed")==5)
stats.span=60
assert(selected("rest")==6 and selected("rest","elapsed")==7)
assert(selected("finish")==8 and selected("finish","elapsed")==9)
stats.total=8
assert(selected("finish")==10 and selected("finish","elapsed")==11)
stats.total=9
assert(selected("finish")==12 and selected("finish","elapsed")>=18)
stats.total=120
roll=.50
assert(selected("finish")>=15)
roll=0
choose=Conversation.timer(timeplan,books,function()return roll end)
assert(selected("begin")==15)
assert(selected("begin","elapsed")==19)
assert(selected("begin")==17)
assert(selected("begin")~=17)

-- Exercise the actual timer update, including a failed settlement and successful retry.
local function make(prefix)
    return {start=prefix,reset=prefix.."-end",pause=prefix.."-hold",phase="work",time="clock"}
end
local interval,count=make("i"),make("c")
interval.skip="i-skip"
local labels={en="label"}
datasets={master={timerSpeech=timeplan,chapters=books},canvas={account={},novel={},locale="en",timers={
    interval=interval,elapsed=count,settings={work={value=1},rest={value=1},loops={value=2}},
    labels={work=labels,rest=labels,elapsed=labels,paused=labels}}}}
local issued,work,fail={},0,false
Account={work=function(dt)work=work+dt end,commit=function(done)
    if done and fail then fail=false return false end
    return true
end}
self={ui_visible=function()end,ui_image=function()end,ui_text=function()end}
Dialogue={offer=function()end,signal=function(kind,id)issued[#issued+1]={kind,assert(id)} end}
local old=math.random
math.random=function()return 0 end
dofile("assets_public/importers/unity/runtime/unity_timers.lua")
local function frame(dt,button)
    timerStep(dt,function(id)return button and button==id end,function()end)
end
frame(0,"i")
frame(5)
frame(0,"i-hold")
frame(35)
frame(0,"i-hold")
assert(#issued==1 and issued[1][2]==1)
frame(55)
assert(issued[2][2]==6)
frame(60)
assert(issued[3][2]>=15)
fail=true
frame(60)
assert(#issued==3 and timerInteraction()=="tapWork")
frame(.1)
assert(work==120 and issued[4][2]==8 and timerInteraction()=="tap")
frame(20,"c")
assert(issued[5][2]==3)
frame(10)
frame(0,"c-hold")
assert(issued[6][2]==5)
frame(1,"c-hold")
assert(issued[7][2]==3)
frame(0,"c-end")
assert(issued[8][2]>=18)
frame(0,"i")
frame(9)
frame(0,"i-end")
assert(issued[10][2]==12)
frame(0,"i")
frame(9)
frame(0,"i-skip")
frame(0,"i-skip")
frame(0,"i-skip")
assert(issued[14][2]>=15 and timerInteraction()=="tap")
math.random=old
