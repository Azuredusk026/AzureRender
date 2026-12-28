dofile("tools/importers/unity/runtime_actor.lua")
local body={state="Read",changes={}}
function body:get()return self.state end
function body:take_animation_events()return {} end
function body:set_animation_parameters(rows)
    for _,v in ipairs(rows)do self[v[1]]=v[2]end
    self.changes[#self.changes+1]=self.input
end
local function resolve()return body end
local function random(list)
    return function()
        assert(#list>0,"unexpected draw")
        return table.remove(list,1)
    end
end
local page={value=20,trigger="Page",path={"Turn"},add=.25,take=1,delay={1,1},cooldown={30,30}}
local hold={value=21,state="Lean",duration=2,add=.25,take=.5,cooldown={12,16}}
local plan={initial=200,interval={3,3},choices={page,hold}}
local spec={node="reader",events={},input="input",gestures={},
    phases={rest={value=5,state="Read",duration=1},work={value=7,state="Write",duration=2}},
    weights={rest=plan,work={initial=5,delayOnEnter=true,interval={2,6},choices={page}}},
    moves={},click={value=4,state="Look",duration=.5},look="look",face="face",talk="talk"}
local rng=random({.7,.55,.95,.9,.98,.4,.1,.99,.1,.54,.85,.02,.9})
local service=Actor.open(spec,resolve,{},{},rng)
local function step(dt,phase,clicked)
    service.step(dt,phase or "rest",clicked)
end
step(.99)
assert(#body.changes==0)
step(.02) -- first sample always selects the base, which distributes mass
assert(not service.busy())
step(2.99)
assert(not body.Page)
step(.02)
assert(service.busy() and body.Page and body.input==20)
body.Page=false
body.state="Other"
step(.05)
body.state="Read"
step(.05)
assert(service.busy(),"Unrelated return through the base is not the requested page turn")
body.state="Turn"
step(.4)
body.state="Read"
step(.1)
assert(body.input==5 and not service.busy())
step(1.1) -- page refunded, only the loop can win
assert(body.input==21 and service.busy())
body.state="Lean"
step(.4)
step(1.4)
assert(body.input==21)
step(.25) -- pending half mass is in cooldown, so fall back to the base
assert(body.input==5 and not body.Page and not service.busy())
body.state="Read"
step(3.1)
assert(not body.Page)
step(3.1)
assert(not body.Page)
step(10)
assert(body.input==21 and service.busy())
step(.1,"work") -- a looping motion must never block a phase change
assert(body.input==7 and not service.busy())
body.state="Write"
step(2,"work")
assert(not body.Page)
step(4,"work")
service.pose(9,0,0,false)
step(25,"work")
assert(body.input==9 and not body.Page)
service.release()
assert(body.input==7)
