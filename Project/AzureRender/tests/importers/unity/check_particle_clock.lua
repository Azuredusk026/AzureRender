-- A visual-only selection keeps moving, and an active score owns the phase.
dofile("assets_public/importers/unity/runtime/runtime_scenery.lua")
local nodes,marks={},{}
local function find(id)
    if not nodes[id] then
        local node={}
        function node:set(_,key,value) self[key]=value end
        function node:set_animation_parameter(name,kind,value)
            assert(name=="Phase" and kind=="float" and value>=0 and value<1)
            self.phase=value
        end
        nodes[id]=node
    end
    return nodes[id]
end
local profile={permitted=function() return true end,preferences=function() return true end,
    preference=function() return true end,get=function(_,fallback) return fallback end}
local audio={markers=function() end,marker=function(key) marks[#marks+1]=key end}
local burst={key="Burst",window=2}
local score={duration=3,marks={{.1,"a"},{.2,"b"},{2.9,"a"}}}
local view={lighting={selector="lights",targets={noon={index=0}}},
    skyViews={selector="sky",targets={Clear=0,Burst=1},initial=0},
    scenery={periods={Clear="noon"},sequences={Burst=score},particleClocks={Burst={node="anim",duration=3}}}}
local api=Scenery.open(view,{environments={{key="Clear"},burst}},profile,audio,find,function() end)
local function at(t)
    assert(math.abs(nodes.anim.phase-t/3)<1e-6)
end
assert(api.select(burst,false))
at(0)
api.step(.45)
at(.45)
assert(#marks==0 and api.sound(burst))
at(0)
api.step(.2)
at(.2)
assert(table.concat(marks)=="ab")
assert(api.preview("Clear",true))
api.step(2.6)
assert(#marks==2 and nodes.sky.index==0)
api.restore()
assert(nodes.sky.index==1)
at(.2)
api.step(2.95)
at(.15)
assert(table.concat(marks)=="abaa")
assert(api.sound(burst))
api.step(.2)
at(.35)
assert(#marks==4)
assert(api.select(burst,false) and nodes.sky.index==0)
api.step(1)
at(.35)
-- The final cue is on the cycle boundary, not on the following tick.
score.duration, score.marks = 60, {{1,"start"},{60,"end"}}
view.scenery.particleClocks.Burst.duration=60
marks={}
assert(api.select(burst,true))
for i=1,7200 do
    api.step(1/60)
    if i%3600==0 then
        assert(#marks==i//1800 and nodes.anim.phase==0)
    end
end
assert(table.concat(marks)=="startendstartend")
