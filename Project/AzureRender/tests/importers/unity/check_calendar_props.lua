dofile("assets_public/importers/unity/runtime/runtime_equipment.lua")
local choices={
    {slot=1,model=10,key="ears"},{slot=1,model=11,key="plain"},{slot=1,model=12,key="wire"},
    {slot=2,model=20,key="vision"},{slot=2,model=21,key="empty"}}
local spec={groups={
    {slot=1,keys={"ears","plain","wire"},initial=1,static={},nodes={{},{},{}}},
    {slot=2,keys={"vision","empty"},initial=1,static={},nodes={{},{}}}},
    props={season={slot=3,initial=0,calendar={key="festival",chapter="welcome"},
                   static={"tree","sled"},swap={slot=1,model=10,skin="plain"}},
           hat={slot=4,initial=0,active="on",inactive="off",swap={slot=1,model=10,skin="plain"}},
           lens={slot=5,initial=0,scenario="lens",calendar={key="lenses",chapter="secret"},static={"bird"},
                 preview="empty",ease=1,targets={flash={controller="glow"}},
                 loop={node="glow",delay=2.5,rise=2,hold=.5,fall=.8,interval=2},
                 pulses={{line=8,command="flash",delay=0,rise=1,hold=1,fall=1}}}},
    layers={}}
for slot,n in ipairs({4,3,2,2,2}) do
    spec.layers[slot]={node="body",parameter=slot,axes={slot},sizes={n}}
end
local status,outputs,saved,value={},{},{},0
local function resolve(key)
    return {set=function(_,owner,name,v)
        if key=="glow" then assert(owner=="azure.material-emission" and name=="gain")value=v
        else assert(owner=="azure.renderable")status[key]=v end
    end,set_animation_parameter=function(_,param,kind,x)outputs[param]=math.floor(x*spec.layers[param].sizes[1]) end}
end
local function bind(key,read)
    return Equipment.bind(spec,{skins=choices},{
        selected=function(slot)return saved[slot]end,
        equip=function(skin)saved[skin.slot]=skin.key return true end,
        permitted=function()return true end,seen=function()return read end,
        episodes={outfit=function()end,calendar={active=function()if key then return {key=key} end end}}
    },resolve)
end
local gear=bind("festival")
assert(outputs[1]==2 and outputs[3]==1 and status.tree and status.sled and not status.bird)
assert(gear.active(1)=="ears" and not next(saved))
gear.enter({id="welcome",type="entry"})
assert(outputs[3]==1 and outputs[1]==2)
gear.restore()
gear.enter({id="other",type="scene"})
assert(not status.tree and outputs[3]==0 and outputs[1]==1)
assert(gear.costume("hat","on") and outputs[1]==2 and outputs[4]==1)
gear.restore()
assert(status.tree and outputs[3]==1 and outputs[4]==0 and not next(saved))
assert(gear.equip(choices[3]) and saved[1]=="wire" and outputs[1]==3)
assert(gear.equip(choices[1]) and saved[1]=="ears" and outputs[1]==2)
gear=bind()
assert(not status.tree and not status.sled and outputs[1]==1 and outputs[3]==0)
gear=bind("lenses")
assert(outputs[2]==2 and outputs[5]==1 and not saved[2] and status.bird)
local function linear(t)return t end
gear.idle(2,linear,false)
assert(value==0)
gear.idle(1.5,linear,false)
assert(value==.5)
gear.idle(1,linear,false)
assert(value==1)
gear.idle(2,linear,false)
assert(value==0)
gear.idle(2,linear,true)
gear.enter({id="secret",type="lens"})
assert(value==0 and status.bird and gear.pulse({op="flash",line=8}))
gear.step(.5,linear)
assert(value==.5)
gear.restore()
assert(value==0 and status.bird and outputs[2]==2 and not saved[2])
gear.enter({id="another",type="scene"})
assert(not status.bird and outputs[2]==1 and outputs[5]==0)
gear.restore()
assert(status.bird and outputs[2]==2 and outputs[5]==1)
gear=bind("lenses",true)
gear.idle(3.5,linear,false)
assert(value==0)
gear.idle(1,linear,true)
assert(value==.5)
gear.idle(1,linear,false)
assert(value==1)
gear.idle(2,linear,false)
assert(value==0)
gear.idle(2.3,linear,false)
assert(value==0)
gear=bind()
assert(outputs[2]==1 and not status.bird and not saved[2])
