dofile("assets_public/importers/unity/runtime/runtime_progress.lua")
dofile("assets_public/importers/unity/runtime/runtime_mixer.lua")
dofile("assets_public/importers/unity/runtime/runtime_scenery.lua")
local saved,blocked,nodes=nil,false,{}
local store={}
function store:read_save(slot) return saved end
function store:try_write_save(slot,data)
    if blocked then return false end
    saved=data
    return true
end
local fail=false
local function find(key)
    if not nodes[key] then
        local n={index=0}
        function n:get(c,k) return self[k] end
        function n:set(c,k,v) self[k]=v end
        function n:try_audio_play() self.playing=not fail return self.playing end
        function n:audio_playing() return self.playing end
        function n:audio_stop() self.playing=false end
        nodes[key]=n
    end
    return nodes[key]
end
local rate={minutes=1,hours=8,award=100}
local rules={thresholds={1},after=1000,points=rate,xp=rate}
local view={lighting={selector="light",targets={am={index=1},pm={index=0}}},
    skyViews={selector="sky",targets={AM=2,PM=1,City=3,Fog=0,Rockets=4},initial=2},
    scenery={periods={AM="am",PM="pm"},sequences={
        Rockets={duration=3,marks={{.1,"tick"},{.2,"bang"},{2.9,"tick"}}}}}}
local free={kind="free"}
local city={key="City",loop="street",window=3,access={kind="purchase",price=65}}
local fog={key="Fog",window=8,access={kind="story",chapter="prologue"}}
local lights={key="Rockets",sequence={"tick","bang"},window=5,access=free}
local master={environments={{key="AM",window=2,access=free},{key="PM",window=1,access=free},city,fog,lights},
    loops={{key="street",asset="street.ogg"}}, events={{key="tick",asset="x.ogg"},{key="bang",asset="y.ogg"}}}
local mixer={groups={ambient=.24},loops={street="bus"},channels={event="short"},markers={"one","two"}}
local function start()
    nodes={}
    local p=Progress.open(store,"x",rules)
    local a=Mixer.open(mixer,master,p,find,function() return 50 end)
    local s=Scenery.open(view,master,p,a,find,function() end)
    return p,a,s
end
local p,a,s=start()
assert(nodes.light.index==1 and nodes.sky.index==2 and not saved)
assert(not s.select(fog) and not s.select(city,true,true))
assert(not a.active("street") and not nodes.bus.playing and not saved)
p.tick("20261228",60)
assert(p.settle() and p.points()==100)
blocked=true
assert(not s.select(city,true,true) and p.points()==100 and not a.active("street"))
blocked,fail=false,true
assert(not s.select(city,true,true) and p.points()==100 and not p.permitted("environments",city))
fail=false
assert(s.select(city,true,true) and nodes.sky.index==3 and a.active("street") and p.points()==35)
assert(s.period("pm") and nodes.sky.index==3 and nodes.light.index==0)
p,a,s=start()
assert(nodes.light.index==0 and s.current()=="City" and nodes.sky.index==3 and a.active("street"))
blocked=true
assert(not s.select(city,true) and nodes.sky.index==3 and a.active("street"))
blocked=false
assert(s.select(city,false) and not s.current() and nodes.sky.index==1 and a.active("street"))
assert(s.select(city,true) and not s.current() and not a.active("street"))
assert(s.select(city,true) and s.current()=="City" and a.active("street"))
s.preview("AM",true)
assert(nodes.light.index==1 and nodes.sky.index==2)
s.preview("Fog",true)
assert(nodes.sky.index==0 and not p.seen("prologue"))
s.restore()
assert(nodes.light.index==0 and nodes.sky.index==3 and p.points()==35)
assert(p.complete("prologue") and s.select(fog) and nodes.sky.index==0 and a.active("street"))
assert(s.select(lights,true))
s.step(.25)
assert(nodes.one.asset=="x.ogg" and nodes.two.asset=="y.ogg" and nodes.one.playing and nodes.two.playing)
assert(s.select(lights,true) and not nodes.one.playing and not nodes.two.playing)
assert(s.sound(lights) and s.audible(lights) and not s.current())
p,a,s=start()
assert(s.audible(lights) and not s.current())
s.step(.12)
assert(nodes.one.playing and nodes.one.asset=="x.ogg")
assert(s.level(lights,25) and math.abs(nodes.one.volume-.06)<1.e-6)
assert(s.sound(lights) and not s.audible(lights))
assert(not s.level(lights,-1))
