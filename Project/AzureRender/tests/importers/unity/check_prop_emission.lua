dofile("assets_public/importers/unity/runtime/runtime_actor.lua")
dofile("assets_public/importers/unity/runtime/runtime_equipment.lua")
dofile("assets_public/importers/unity/runtime/runtime_novel.lua")
local values={}
local function resolve(key)
    return {set=function(_,kind,name,v)
        assert(kind=="azure.material-emission" and name=="gain" and v>=0 and v<=1)
        values[key]=v
    end}
end
local prop={scenario="Festival",initial=0,slot=2,ease=6,
    targets={First={controller="A"},Second={controller="B"}},
    pulses={{command="First",line=1,delay=1,rise=1,hold=1,fall=1},
            {command="Second",line=2,delay=0,rise=0,hold=2,fall=0},
            {command="First",line=3,delay=.25,rise=2,hold=0,fall=.5}}}
local gear=Equipment.bind({groups={},layers={},props={festival=prop}},{skins={}},{},resolve)
local actor=Actor.open({node="hero",gestures={},phases={}},resolve,gear,{})
local function play(ty)
    gear.enter({type=ty})
    return Novel.perform({actor=actor,gear=gear,audio={stop=function()end}})
end
local function first(h,restore) h.command({op="First",line=1},restore) end
local host=play("Other")
first(host)
host.step(1.5)
assert((values.A or 0)==0)
host.stop()
host=play("Festival")
first(host,true)
host.step(1.5)
assert((values.A or 0)==0)
first(host)
host.step(.5)
assert((values.A or 0)==0)
host.command({op="Second",line=2})
host.step(.5)
assert(values.B==1 and (values.A or 0)==0)
host.step(.5)
assert(values.A==.75 and values.B==1)
host.step(1)
assert(values.A==1 and values.B==0)
host.step(1)
assert(values.A==.25)
host.step(1)
assert(values.A==0)
-- A future cue does not pre-empt its predecessor until its actual start.
first(host)
host.step(1.5)
host.command({op="First",line=3})
host.step(.125)
assert(values.A>.75)
host.step(.125)
assert(values.A==0)
host.step(1)
assert(values.A==.75)
first(host)
host.stop()
assert(values.A==0)
host.step(3)
assert(values.A==0 and values.B==0)
