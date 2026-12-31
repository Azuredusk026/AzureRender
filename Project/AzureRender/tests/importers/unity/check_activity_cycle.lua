-- Exercise policy with synthetic names, a non-initial desk and no source numeric IDs.
dofile("assets_public/importers/unity/runtime/runtime_activities.lua")
local function loop(k) return {state=k,value=k,duration=1} end
local plan={
    work={"a","b","c"},rest={"read","nap","sip","forward","music"},first={"read","sip","music"},
    home="a",initial={rest="read",work="c"},seconds={},desk={a="left",b="center",c="right"},
    hot="sip",sleep="nap",restricted="forward",requiredDesk="left",sleepChance=100,
    clickDelay=3,clickChance=100,changeDelay=15,changeChance=100,wait=500,chance=0,
    paths={},rows={}
}
for _,key in ipairs(plan.work) do
    plan.paths[key]={}
    for _,other in ipairs(plan.work) do if key~=other then plan.paths[key][other]=key..other end end
    plan.rows[key]={base=loop(key)}
end
for _,key in ipairs(plan.rest) do plan.seconds[key]={10,10} plan.rows[key]={base=loop(key)} end
plan.rows.music.alternative=loop("other")
plan.rows.music.probability=50
plan.rows.nap.sleep={gain=100,loss=100,threshold=70,probability=100,interval={1,1},hold=.5,
    asleep=loop("asleep"),wake=loop("jump"),finish={state="done",automatic="short",duration=2}}
plan.rows.sip.tea={initial=1,interval={1,1},add=1,take=1,cooldown={0,0},delay={1,1},
    maker={value="maker",path={"start","pour","end"}},rates={.2,.8},increment=1,rest=10,
    hot=loop("hot"),warm=loop("warm"),cool={trigger="cool",path={"cooling"}},stretch=loop("stretch")}
local drink,hot,blocked,roll=nil,false,false,0
local audio={refill=function()return drink end,hot=function()return hot end}
local function make(achieved)
    return Activities.open(plan,audio,function()return roll end,function()return blocked end,achieved)
end
local cycle=make()
assert(cycle.current("rest").base.state=="read")
assert(cycle.move("work","left",1)=="ac" and not cycle.current("rest"))
assert(cycle.move("rest","right",8)=="ca")
assert(not cycle.clicked(9,"left"))
assert(cycle.clicked(12,"left"))
assert(cycle.current("rest").base.state=="sip")
assert(cycle.move("work","right",17)=="ca")
assert(cycle.move("work","left",32)=="ab")
assert(cycle.current("work").base.state=="b")
assert(not cycle.move("rest","center",36))
assert(cycle.current("rest").base.state=="music")
roll=.99
cycle.enter("rest")
assert(cycle.current("rest").base.state=="other")
roll=0
cycle=make()
drink="hot"
cycle.move("rest","left",2)
cycle.enter("rest")
local function tick(name,now,dt)
    return cycle.step(dt or 1,name,now,"left",true)
end
local kind,row=tick("sip",3)
assert(kind=="motion" and row.value=="maker" and cycle.holding())
assert(tick("elsewhere",4)=="wait")
kind,row=tick("start",5)
assert(kind=="motion" and row.value=="sip" and cycle.holding())
drink,hot=nil,true
assert(tick("pour",6)=="wait")
assert(tick("end",7)=="wait")
assert(tick("sip",8)=="wait" and not cycle.holding())
roll=.6
tick("sip",9)
kind,row=tick("sip",10)
assert(kind=="motion" and row.value=="hot")
kind,row=tick("hot",11)
assert(kind=="motion" and row.value=="sip")
tick("sip",12)
assert(not cycle.holding())
-- A single roll between the two rates distinguishes a positive stat from a missing or negative result.
local function firstSip(check)
    roll=0
    local sampler=make(check)
    sampler.move("rest","left",12)
    sampler.enter("rest")
    roll=.6
    assert(sampler.step(1,"sip",13,"left",true)=="wait")
    local motion,choice=sampler.step(1,"sip",14,"left",true)
    assert(motion=="motion")
    return choice
end
drink,hot=nil,true
local calls=0
local function positive() calls=calls+1 return true end
assert(firstSip(nil)==plan.rows.sip.tea.hot)
assert(firstSip(function()return false end)==plan.rows.sip.tea.hot)
assert(firstSip(positive)==plan.rows.sip.tea.cool and calls==1)
hot=false
assert(firstSip(positive)==plan.rows.sip.tea.warm and calls==1)

-- A touch while falling asleep cannot wake the actor, and the jump waits for its voice.
plan.first={"read","nap"}
roll=0
cycle=make()
cycle.move("rest","left",12)
cycle.enter("rest")
assert(cycle.protected())
kind,row=tick("nap",13)
assert(kind=="motion" and row.state=="asleep")
assert(cycle.touch("falling")==nil)
assert(cycle.touch("asleep").state=="jump" and cycle.holding())
blocked=true
assert(tick("jump",14)=="wait")
blocked=false
assert(tick("jump",15)=="wait")
assert(tick("jump",15.4,.4)=="wait")
kind,row=tick("jump",15.5,.1)
assert(kind=="motion" and row.state=="done")
assert(tick("short",15.6,.1)=="rotate")
assert(cycle.current("rest").base.state~="nap")
cycle=make()
cycle.move("rest","left",12)
cycle.enter("rest")
tick("nap",13)
assert(tick("asleep",14)=="rotate")

-- The graph can have a nameless cyclic idle that is not used as an immediate story cue.
dofile("assets_public/importers/unity/runtime/runtime_actor.lua")
local body={state="initial"}
function body:get() return self.state end
function body:set_animation_parameters(fields)
    for _,v in ipairs(fields) do self[v[1]]=v[2] end
end
function body:play_animation_state(state,fields)
    self.state=state
    self:set_animation_parameters(fields)
end
local initial=plan.rows.nap.base
plan.initial.rest="nap"
local spec={node="root",input="motion",gestures={},events={},phases={rest=initial},cycle=plan,
    stage={value=0,trigger="Story"},objects={initial="left",modes={},props={},entryStates={}},
    look="look",talk="talk",face="face"}
local agent=Actor.open(spec,function()return body end,{},audio)
agent.activities(function()return false end)
agent.enter()
body.state="scene"
agent.release()
assert(body.state==initial.state and body.motion==initial.value and body.Story==false)

-- A two-position companion is eligible ahead of independent random interludes.
local forward={value=80,state="raise",event="lift"}
local backward={value=82,state="lower",event="drop"}
local policy={initial={work="type",rest="left"},home="type",desk={type="at"},work={"type"},
    rest={"left","right"},first={"left","right"},seconds={left={10,10},right={10,10}},
    rows={left={base=loop("left")},right={base=loop("right")}},
    wild={loop("stretch")},wait=100,chance=25,
    alternating={{actions={forward,backward},initial=1,first={40,60},["repeat"]={200,400}}}}
local chance=0
local prop=Activities.open(policy,{refill=function()end},function()return chance end,function()end)
prop.enter("rest")
local function nextAction(now,expected)
    local kind,row=prop.step(1,"left",now,"at",true)
    assert(kind==(expected and "wild" or "rotate") and row==expected)
    prop.enter("rest")
end
assert(not prop.step(1,"left",5,"at",true))
assert(not prop.step(1,"left",10,"at",false))
chance=.25
nextAction(10)
chance=0
nextAction(20,forward)
prop.event("other",21)
nextAction(30,forward)
chance=.5
prop.event("lift",31)
prop.event("lift",44)
chance=0
nextAction(80)
nextAction(90,backward)
prop.event("drop",91)
nextAction(100,policy.wild[1])
nextAction(110)
nextAction(290,policy.wild[1])
nextAction(300,forward)
policy.alternating[1].initial=2
local reversed=Activities.open(policy,audio,function()return 0 end,function()end)
reversed.enter("rest")
local _,action=reversed.step(1,"left",10,"at",true)
assert(action==backward)
