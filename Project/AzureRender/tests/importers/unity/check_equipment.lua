dofile("assets_public/importers/unity/runtime/runtime_progress.lua")
dofile("assets_public/importers/unity/runtime/runtime_equipment.lua")
local saves,fail={},false
local store={}
function store:read_save(k) return saves[k] end
function store:try_write_save(k,v) if fail then return false end saves[k]=v return true end
local function load()
    return Progress.open(store,"player",{thresholds={10},after=1000,
                           xp={minutes=1,award=1,hours=12},points={minutes=1,award=50,hours=12}})
end
local nodes,params={},{}
local function resolve(id)
    return {
        set=function(_,c,k,v) assert(c=="azure.renderable" and k=="visible") nodes[id]=v end,
        set_animation_parameter=function(_,k,t,v) assert(t=="float") params[k]=v end
    }
end
local master={skins={
    {key="plain",id=0,slot=2,access={kind="free"}},
    {key="blue",id=32,slot=2,access={kind="purchase",price=10}},
    {key="prize",id=10,slot=4,access={kind="story",chapter="first"}},
    {key="headset",id=11,slot=4,access={kind="free"}}
}}
local spec={props={book={slot=5,initial=1}},groups={
    {slot=2,keys={"plain","blue"},initial=1,carry=true,portable={a=true,b=true},static={"a","b","c"},nodes={{"a"},{"b","c"}}},
    {slot=4,keys={"prize","headset"},initial=1,optional=true,static={},nodes={{},{}}}},
    layers={{node="actor",parameter="swap",axes={2,4},sizes={3,3}},
            {node="actor",parameter="book",axes={5},sizes={2}}}}
spec.groups[1].sites={shelf={static={"s1","s2"},nodes={{"s1"},{"s2"}}}}
local profile=load()
local gear=Equipment.bind(spec,master,profile,resolve)
assert(nodes.a and not nodes.b and not nodes.c and params.swap==1.5/9)
assert(gear.active(4)=="prize" and not profile.permitted("skins",master.skins[3]))
assert(params.book==.75)
gear.visible("book",false)
assert(params.book==.25 and params.swap==1.5/9)
assert(not gear.equip(master.skins[2]) and gear.active(2)=="plain")
assert(gear.equip(master.skins[4]) and params.swap==2.5/9)
assert(not gear.equip(master.skins[3]))
assert(profile.tick("20260324",60) and profile.settle())
assert(profile.purchase("skins",master.skins[2]) and profile.points()==40)
assert(gear.equip(master.skins[2]) and not nodes.a and nodes.b and nodes.c)
gear.hold(true)
assert(not nodes.a and not nodes.b and nodes.c and params.swap==8.5/9)
gear.hold("shelf")
assert(not nodes.a and not nodes.b and nodes.c and params.swap==2.5/9 and nodes.s2 and not nodes.s1)
assert(gear.equip(master.skins[1]) and nodes.s1 and not nodes.s2 and not nodes.a)
assert(gear.equip(master.skins[2]) and nodes.s2 and not nodes.s1 and not nodes.b)
gear.hold(true)
assert(not nodes.s2 and not nodes.s1 and params.swap==8.5/9)
gear.hold(false)
assert(nodes.b and nodes.c and params.swap==2.5/9)
fail=true
assert(not gear.equip(master.skins[1]) and nodes.b and not nodes.a)
fail=false
assert(not gear.remove(2) and gear.remove(4) and params.swap==.5/9)
gear=Equipment.bind(spec,master,load(),resolve)
assert(gear.active(4)=="" and gear.active(2)=="blue" and nodes.b)
assert(profile.complete("first",{}) and gear.active(4)=="")
gear=Equipment.bind(spec,master,load(),resolve)
assert(gear.equip(master.skins[3]) and params.swap==1.5/9)

local original=saves.player
local temp=gear.preview("headset")
assert(temp and gear.active(4)=="headset" and saves.player==original)
gear.restore()
assert(gear.active(4)=="prize" and saves.player==original)
assert(not gear.preview("wrong"))

-- Story-only costume overlays drive both the attached prop and its shape.
master.skins[3].model,master.skins[4].model=30,31
spec.props.SetCap={slot=6,initial=0,active="Visor",inactive="Bare",swap={slot=4,model=30,skin="headset"}}
table.insert(spec.layers,{node="actor",parameter="head",axes={6},sizes={2}})
gear=Equipment.bind(spec,master,load(),resolve)
assert(params.head==.25 and gear.active(4)=="prize")
assert(not gear.costume("SetCap","Missing"))
assert(gear.costume("SetCap","Visor") and params.head==.75 and gear.active(4)=="headset")
assert(gear.costume("SetCap","Visor") and saves.player==original)
assert(gear.costume("SetCap","Bare") and params.head==.25 and gear.active(4)=="prize")
assert(gear.costume("SetCap","Visor"))
gear.restore()
assert(params.head==.25 and gear.active(4)=="prize" and saves.player==original)
assert(gear.remove(4))
assert(gear.costume("SetCap","Visor") and gear.active(4)=="")
gear.restore()
assert(params.head==.25 and gear.active(4)=="")

-- Event-only props cover both a rig and standalone meshes. Exit restores the exact preset.
assert(gear.equip(master.skins[3]))
original=saves.player
spec.props.Spring={slot=7,initial=0,scenario="Spring",preview="headset",static={"frame","lens"}}
table.insert(spec.layers,{node="actor",parameter="visitor",axes={7},sizes={2}})
gear=Equipment.bind(spec,master,load(),resolve)
assert(not nodes.frame and not nodes.lens and params.visitor==.25)
gear.enter({type="Autumn"})
assert(not nodes.frame and not nodes.lens and params.visitor==.25 and gear.active(4)=="prize")
gear.enter({type="Spring"})
assert(nodes.frame and nodes.lens and params.visitor==.75 and gear.active(4)=="headset")
gear.enter({type="Spring"})
gear.restore()
assert(not nodes.frame and not nodes.lens and params.visitor==.25 and gear.active(4)=="prize")
assert(saves.player==original)
