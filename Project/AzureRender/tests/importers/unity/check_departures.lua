dofile("assets_public/importers/unity/runtime/runtime_departures.lua")

local plan={
    interval=60,first={1,1},work={2,2},rest={2,2},normal=100,cold=100,
    voices={31,32},hours={11,15},kitchen={0,100},snack={0,100},timeout=30,
    far={stay={12,12},force=7},sofa={stay={21,21},force=3},
    audio={cold="ice",snack="door",common={"sink"},walk="walk",kitchen="busy",scale={.2,.8}},
    choices={{category="Fruit",weight=1,voices={42}},
             {category="Cake",weight=5,voices={44},requires="permission"}}
}
local actions={
    base={state="seat",duration=1},cold={state="cup",duration=2},far={state="go",duration=1},
    sofa={state="stay"},reset=.5,
    groups={Fruit={role="bowl",chance=100},Cake={role="box",chance=0}},
    motions={Fruit={state="pear",wait="chew"},Cake={state="cake",wait="taste"}}
}
local props={
    bowl={variants={styles={{rare=false,motion="Fruit"},{rare=false,motion="Fruit"}}}},
    box={variants={styles={{rare=true,motion="Cake"},{rare=false,motion="Cake"}}}}
}
local pending,spoken,drink,gate,declined,blocking,hour,history,cycle,service
local function record(x) history[#history+1]=x end
local function make()
    pending,spoken,drink,gate,declined,blocking,hour,history,cycle=nil,nil,nil,nil,nil,nil,12,{},0
    local hooks={props=props,seen=function(key)return key=="permission" and gate end,
        hour=function()return hour end,random=function()return .83 end,
        speak=function(id) record("v"..id) spoken=id return true end,
        blocked=function()return blocking or spoken end, trigger=function(q)record(q.state)end,
        variant=function(k,n)record(k..(n or "-"))end,
        seat=function()record("seated")end, clear=function()record("clear")end,
        face=function()record("face")end,
        selector=function()return {step=function()cycle=cycle+1 end} end,
        audio={motion=function(k)record(k)end,waiting=function(k)return pending==k end,
               cancelMotion=function(k)record("cancel"..k)end,
               refill=function(kind)
                   if not kind then return drink end
                   assert(kind==drink)
                   drink=nil
                   record("fill")
                   return true
               end}}
    service=Departures.open(plan,actions,hooks)
end
local now=0
local function step(dt,state,mode,enabled,offer)
    now=now+dt
    return service.step(dt,state,now,mode or "tap",enabled~=false,offer or false)
end
local function expect(s)
    assert(table.concat(history,",")==s,table.concat(history,",").." vs "..s)
end
local function start()
    assert(step(0,"rest"))
    assert(service.active() and step(0,"seat") and spoken)
    step(.1,"seat")
    spoken=nil
    step(.1,"seat")
end
local function completed()
    step(.2,"seat")
    step(1,"seat")
    assert(not service.active())
end
local function shift()
    step(0,"rest","tapWork")
    step(60,"work","tapWork")
end
-- A menu and speech can defer the selected plan. Neither consumes a second lottery.
make()
shift()
blocking=true
assert(not step(0,"rest","tap",false) and not service.active())
blocking=false
start()
expect("seat,v32,go")
pending="walk"
step(1.1,"go")
expect("seat,v32,go")
pending=nil
step(.2,"go")
step(9,"go")
expect("seat,v32,go,door")
pending="busy"
step(4,"go")
expect("seat,v32,go,door")
pending=nil
step(.1,"go")
step(.1,"chew")
assert(spoken==42)
spoken=nil
step(.1,"chew")
step(.5,"bite")
completed()
expect("seat,v32,go,door,bowl2,pear,v42,seat,face,bowl-,clear,seated")
-- A subsequent short session is below the new work threshold. A cold trip preserves that work.
shift()
assert(not step(0,"rest"))
drink="cold"
assert(step(60,"rest"))
step(0,"seat")
assert(spoken==31)
spoken=nil
step(.1,"seat")
step(2.1,"cup")
step(11,"cup")
completed()
assert(not drink)
assert(table.concat(history,","):match("v31,cup,ice,fill,seat,clear,seated$"))
gate=true
shift()
start()
step(10,"go")
step(3,"go")
step(.2,"taste")
assert(spoken==44)
service.cancel()
assert(not service.active() and table.concat(history,","):match("box2,cake,v44,box%-,clear$"))
-- Inclusive lower bound and exclusive upper bound for the time override.
make()
hour=15
step(60,"rest")
assert(not step(60,"rest","tap",true,true))
step(60,"rest","tap",false)
start()
step(1,"stay")
step(1,"stay")
assert(cycle>0)
step(.5,"stay","tapWork")
expect("seat,v32,stay")
step(1,"stay","tapWork")
completed()
expect("seat,v32,stay,seat,clear,seated")
-- Conditional returns skip the snack when a timer starts while out.
make()
hour=11
shift()
start()
step(4,"go")
step(2,"go","tapWork")
step(2,"go","tapWork")
completed()
assert(not table.concat(history,","):match("bowl"))
-- A failed transition releases the actor. Unavailable drinks invalidate a pending cold trip.
make()
drink="cold"
step(60,"rest","tap",false)
drink=nil
assert(not step(0,"rest"))
step(60,"rest")
step(31,"unknown")
assert(not service.active())
