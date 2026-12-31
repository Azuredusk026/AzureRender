dofile("assets_public/importers/unity/runtime/runtime_equipment.lua")
local values={}
local node={set_animation_parameter=function(_,key,kind,n)
    assert(key=="parts" and kind=="float")
    values[#values+1]=math.floor(n*7)
end}
local variants={styles={{offset=0},{offset=3}},stride=3}
local spec={groups={},layers={{parameter="parts",axes={8},sizes={7}}},
            props={plate={slot=8,count=7,initial=0,variants=variants}}}
local gear=Equipment.bind(spec,{skins={}},{},function() return node end)
gear.variant("plate",2)
assert(#values==1)
gear.parts("plate",1)
gear.parts("plate",1)
gear.parts("plate",3)
gear.parts("plate",0)
gear.variant("plate",nil)
gear.parts("plate",2)
assert(table.concat(values,",")=="0,4,6,0,2")
assert(not pcall(gear.variant,"plate",4))
assert(not pcall(gear.parts,"plate",4))
assert(not pcall(gear.parts,"plate",-1))
